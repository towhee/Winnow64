#include "Main/mainwindow.h"
#include "Cache/pipelinecounters.h"
#include "Utilities/waitcursor.h"
#ifdef Q_OS_LINUX
#include "Utilities/linux.h"
#endif
#include "Utilities/panelprobe.h"
#include "Develop/workingimagecache.h"
#include "Develop/subjectmask.h"
#include "Develop/skymask.h"
#include "Develop/depthmask.h"
#include "Develop/lightmask.h"
#include "Develop/aimaskprobe.h"
#include "ImageFormats/Raw/rawformat.h"
#include "ImageFormats/Raw/pmrid.h"
#include "ImageFormats/Raw/pmridcache.h"
#include "Develop/rawrender.h"
#include "Cache/devpreviewcache.h"
#include "Cache/catalog.h"
#include "Cache/mountsnapshot.h"
#include "Cache/pathkey.h"
#include "Main/catalogenumerate.h"
#include "Cache/cachedb.h"
#include "Datamodel/userdb.h"
#include <QSqlQuery>
#include <QDesktopServices>
#include <QCheckBox>
#include <QMessageBox>
#include <QRegularExpression>
#include <QPushButton>
#include <QSysInfo>
#include "Metadata/keywordpaths.h"
#include "ui_metadatareport.h"
#include "ui_shortcutsform.h"

#if defined(Q_OS_MAC)
#include "Utilities/mac.h"
#endif

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX        // keep windows.h min/max macros from breaking std::min/max
#endif
#include <windows.h>
#include <mapi.h>
#include <vector>
#endif

void MW::fitDiagnostics(QDialog *dlg, QTextBrowser *textBrowser)
{
    if (G::isLogger) G::log("MW::fitDiagnostics");

    QFont courier("Courier", 12);
    textBrowser->setFont(courier);
    QFontMetrics metrics(textBrowser->font());
    textBrowser->setTabStopDistance(3 * metrics.horizontalAdvance(' '));
    QStringList lines = textBrowser->toPlainText().split('\n');
    int padding = 70;
    int maxWidth = 0;
    int maxHeight = 1200;

    // get widest line + add padding at end
    for (const QString &line : lines) {
        int width = metrics.horizontalAdvance(line);
        if (width > maxWidth) {
            maxWidth = width;
        }
    }
    maxWidth += padding;

    // Calculate total text height
    int lineHeight = metrics.height();
    int totalHeight = lineHeight * lines.size() + padding;

    int w, h;

    w = maxWidth;
    totalHeight < maxHeight ? h = totalHeight : h = 1200;
    // qDebug() << "MW::fitDiagnostics"
        // << w << h << G::displayPhysicalHorizontalPixels << G::displayPhysicalVerticalPixels;
    if (w > G::displayPhysicalHorizontalPixels) w = G::displayPhysicalHorizontalPixels - 100;
    if (h > G::displayPhysicalVerticalPixels) h = G::displayPhysicalVerticalPixels - 100;

    dlg->resize(w, h);
}

void MW::reportState(QString title)
{
    if (G::isLogger) G::log("MW::reportState");
    qDebug()
        << "\nWINNOW STATE" << title
        << "\nFLAGS:"
        << "\nG::isInitializing                      " << G::isInitializing
        << "\ndm->loadingModel                       " << dm->loadingModel
        << "\ndm->basicFileInfoLoaded                " << dm->basicFileInfoLoaded
        << "\nG::allMetadataAttempted                   " << G::allMetadataAttempted
        << "\nG::iconChunkLoaded                        " << G::iconChunkLoaded
        << "\nG::stop                                " << G::stop
        << "\nG::isFirstImageNewInstance     " << G::isFirstImageNewInstance

//        << "\nisDragDrop                             " << isDragDrop
//        << "\nG::ignoreScrollSignal                  " << G::ignoreScrollSignal
//        << "\nG::isRunningBackgroundIngest           " << G::isRunningBackgroundIngest
//        << "\nturnOffEmbellish                       " << turnOffEmbellish

        << "\nTHREADS:"
        << "\nImageCache   isRunning                 " << imageCache->isRunning()
        << "\nBuildFilters isRunning                 " << buildFilters->isRunning()

        << "\nPOSITION:"
        << "\nG::mode                                " << G::mode
        << "\ncentralLayout->currentIndex()          " << centralLayout->currentIndex()
        << "\nG::currRootFolder                      " << dm->folderList.at(0)
        << "\ncurrentKey                             " << dm->currentKey
        << "\ncurrentRow                             " << dm->currentSfRow
        << "\ncurrentSfIdx                           " << dm->currentSfIdx
        << "\ncurrentDmIdx                           " << dm->currentDmIdx
        << "\nG::availableMemoryMB                   " << G::availableMemoryMB
        << "\nG::winnowMemoryBeforeCacheMB           " << G::winnowMemoryBeforeCacheMB
        << "\nG::metaCacheMB                         " << G::metaCacheMB
        ;
}

void MW::reportWorkspaceState()
{
    if (G::isLogger) G::log("MW::reportWorkspaceState");
    WorkspaceData w;
    snapshotWorkspace(w);
    qDebug() << G::t.restart()
             << "\t" << "\nisMaximized" << w.isFullScreen
             << "\nisWindowTitleBarVisible" << w.isWindowTitleBarVisible
             //<< "\nisMenuBarVisible" << w.isMenuBarVisible
             << "\nisStatusBarVisible" << w.isStatusBarVisible
             << "\nisFolderDockVisible" << w.isFolderDockVisible
             << "\nisFavDockVisible" << w.isFavDockVisible
             << "\nisFilterDockVisible" << w.isFilterDockVisible
             << "\nisCatalogDockVisible" << w.isCatalogDockVisible
             << "\nisMetadataDockVisible" << w.isMetadataDockVisible
             << "\nisEmbelDockVisible" << w.isEmbelDockVisible
             << "\nisDevelopDockVisible" << w.isDevelopDockVisible
             << "\nisHistoryDockVisible" << w.isHistoryDockVisible
             << "\nisPresetsDockVisible" << w.isPresetsDockVisible
             << "\nisThumbDockVisible" << w.isThumbDockVisible
             << "\nthumbSpacing" << w.thumbSpacing
             << "\nthumbPadding" << w.thumbPadding
             << "\nthumbWidth" << w.thumbWidth
             << "\nthumbHeight" << w.thumbHeight
             << "\nlabelFontSize" << w.labelFontSize
             << "\nshowThumbLabels" << w.showThumbLabels
             << "\nthumbSpacingGrid" << w.thumbSpacingGrid
             << "\nthumbPaddingGrid" << w.thumbPaddingGrid
             << "\nthumbWidthGrid" << w.thumbWidthGrid
             << "\nthumbHeightGrid" << w.thumbHeightGrid
             << "\nlabelFontSizeGrid" << w.labelFontSizeGrid
             << "\nshowThumbLabelsGrid" << w.showThumbLabelsGrid
             << "\nshowShootingInfo" << w.isImageInfoVisible
             << "\nisLoupeDisplay" << w.isLoupeDisplay
             << "\nisGridDisplay" << w.isGridDisplay
             << "\nisTableDisplay" << w.isTableDisplay
             << "\nisCompareDisplay" << w.isCompareDisplay
             // << "\nisEmbelDisplay" << w.isEmbelDisplay
                ;
}

void MW::reportMetadata()
{
    if (G::isLogger) G::log("MW::reportMetadata");
    if (dm->rowCount()) diagnosticsMetadata();
    else G::popup->showPopup("No image selected");
}

// Diagnostic Reports

//QString MW::d(QVariant x)
//// helper function to convert variable values to a string for diagnostic reporting
//{
//    return QVariant(x).toString();
//}

void MW::diagnosticsAll()
{
    if (G::isLogger) G::log("MW::diagnosticsAll");
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << this->diagnostics();
    rpt << gridView->diagnostics();
    rpt << thumbView->diagnostics();
    rpt << imageView->diagnostics();
    rpt << embelProperties->diagnostics();
    rpt << metadata->diagnostics(dm->currentSourcePath());
    rpt << dm->diagnostics();
    rpt << pipelineSyncCounters();
    diagnosticsReport(reportString);
}

QString MW::pipelineSyncCounters()
{
/*
    Help > Diagnostics > Pipeline sync counters: the pipeline's self-repairs this session
    (Cache/pipelinecounters.h, Documentation 4.4.19). Session totals, unlike ImageCache's
    lifetime counters, which restart with every folder load.
*/
    if (G::isLogger) G::log("MW::pipelineSyncCounters");
    using namespace PipelineCounters;
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    auto num = [](quint64 v) { return QString::number(v).rightJustified(8); };
    auto n = [&num](const std::atomic<quint64> &c) {
        return num(c.load(std::memory_order_relaxed));
    };
    rpt << Utilities::centeredRptHdr('=', "Pipeline Sync Counters (this session)");
    rpt << "\nEach is a moment the pipeline caught itself out of step and recovered."
           "\nA count that climbs while you browse normally says where to look.\n";

    rpt << "\nLoupe watchdog (current image not shown 1 s after a miss)";
    rpt << "\n  repainted (cached but not shown) : " << n(watchdogRepaints);
    rpt << "\n  position re-posted               : " << n(watchdogReposts);
    rpt << "\n  gave up (not shown after 5 s)    : " << n(watchdogGaveUp);
    rpt << "\n";

    rpt << "\nImage cache";
    rpt << "\n  late decodes (row left the queue): " << n(lateDecodes);
    rpt << "\n  images at the attempt cap        : " << n(attemptCapImages);
    rpt << "\n";

    const QHash<QString, quint64> byClashSite = clashes();
    quint64 total = 0;
    for (quint64 c : byClashSite) total += c;
    rpt << "\nInstance clashes (a result for a model instance that had moved on)"
           "\n  Expected after a folder change, filter, sort or version insert: results"
           "\n  still in flight are dropped. Worth a look when they climb without one.";
    rpt << "\n  total                            : " << num(total);
    QStringList sites = byClashSite.keys();
    std::sort(sites.begin(), sites.end(), [&](const QString &a, const QString &b) {
        return byClashSite.value(a) > byClashSite.value(b);
    });
    for (const QString &site : std::as_const(sites))
        rpt << "\n    " << num(byClashSite.value(site)) << "  " << site;
    rpt << "\n";
    return reportString;
}

void MW::diagnosticsPipelineSync()
{
    diagnosticsReport(pipelineSyncCounters(), "Winnow Diagnostics: Pipeline sync counters");
}

void MW::diagnosticsCurrent()
{
    if (G::isLogger) G::log("MW::diagnosticsCurrent");
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << dm->diagnosticsForCurrentRow();
    rpt << metadata->diagnostics(dm->currentSourcePath());
    diagnosticsReport(reportString);
}

QString MW::diagnostics()
{
    if (G::isLogger) G::log("MW::diagnostics");
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << Utilities::centeredRptHdr('=', "MainWindow Diagnostics");
    rpt << "\n";

    rpt << "\n" << "Winnow version = " << G::s(version);
    rpt << "\n" << "Winnow executable dir = " << G::s(qApp->applicationDirPath());
    rpt << "\n" << "Winnow executable path = " << G::s(qApp->applicationFilePath());
#ifdef Q_OS_WIN
    rpt << "\n";
    rpt << "\n" << "Preprocessor operating system";
    rpt << "\n" << "WINVER = " << G::s(WINVER);
    rpt << "\n" << "_WIN32_WINNT = " << G::s(_WIN32_WINNT);
    rpt << "\n" << "NTDDI_VERSION = " << G::s(NTDDI_VERSION);
#endif
    rpt << "\n";

    rpt << "\n" << "Settings iniPath = " << iniPath;
    rpt << "\n";

    rpt << "\n" << "G::winOutProfilePath = " << G::winOutProfilePath;
    rpt << "\n" << "G::strFontSize = " << G::strFontSize;
    rpt << "\n" << "G::displayPhysicalHorizontalPixels = " << G::s(G::displayPhysicalHorizontalPixels);
    rpt << "\n" << "G::displayPhysicalVerticalPixels = " << G::s(G::displayPhysicalVerticalPixels);
    rpt << "\n" << "G::displayVirtualHorizontalPixels = " << G::s(G::displayVirtualHorizontalPixels);
    rpt << "\n" << "G::displayVirtualVerticalPixels = " << G::s(G::displayVirtualVerticalPixels);
    rpt << "\n" << "G::actDevicePixelRatio = " << G::s(G::actDevicePixelRatio);
    rpt << "\n" << "G::sysDevicePixelRatio = " << G::s(G::sysDevicePixelRatio);
    rpt << "\n" << "G::fontSize = " << G::s(G::fontSize);
    rpt << "\n" << "G::ptToPx = " << G::ptToPx;
    rpt << "\n" << "G::dpi = " << G::dpi;

    rpt << "\n";

    rpt << "\n" << "G::isInitializing = " << G::s(G::isInitializing);
    rpt << "\n" << "G::stop = " << G::s((bool)G::stop);
    rpt << "\n";
    rpt << "\n" << "G::allMetadataAttempted = " << G::s((bool)G::allMetadataAttempted);
    rpt << "\n" << "G::iconChunkLoaded = " << G::s((bool)G::iconChunkLoaded);
    rpt << "\n" << "dm->abortLoadingModel = " << G::s(dm->abort);
    rpt << "\n" << "dm->loadingModel = " << G::s(dm->loadingModel);
    rpt << "\n" << "dm->instance = " << G::s((int)dm->instance);
    rpt << "\n" << "G::dmInstance = " << G::s((int)G::dmInstance);
    rpt << "\n";

    rpt << "\n" << "G::isRory = " << G::s(G::isRory);
    rpt << "\n" << "G::useApplicationStateChanged = " << G::s(G::useApplicationStateChanged);
    rpt << "\n" << "G::useZoomWindow = " << G::s(G::useZoomWindow);
    rpt << "\n" << "G::useFSTreeCount = " << G::s(G::useFSTreeCount);
    rpt << "\n" << "G::useReadMeta = " << G::s(G::useReadMeta);
    rpt << "\n" << "G::useReadIcons = " << G::s(G::useReadIcons);
    rpt << "\n" << "G::useImageCache = " << G::s(G::useImageCache);
    rpt << "\n" << "G::useImageView = " << G::s(G::useImageView);
    rpt << "\n" << "G::useInfoView = " << G::s(G::useInfoView);
    rpt << "\n" << "G::useMultimedia = " << G::s(G::useMultimedia);
    rpt << "\n" << "G::useUpdateStatus = " << G::s(G::useUpdateStatus);
    rpt << "\n" << "G::useFilterView = " << G::s(G::useFilterView);
    rpt << "\n" << "G::useProcessEvents = " << G::s(G::useProcessEvents);
    rpt << "\n";
    rpt << "\n" << "G::strFontSize = " << G::s(G::strFontSize);
    rpt << "\n" << "G::fontSize = " << G::s(G::fontSize);
    rpt << "\n" << "G::dpi = " << G::s(G::dpi);
    rpt << "\n" << "G::ptToPx = " << G::s(G::ptToPx);
    rpt << "\n";
    rpt << "\n" << "G::labelNoneColor = " << G::s(G::labelNoneColor);
    rpt << "\n" << "G::labelRedColor = " << G::s(G::labelRedColor);
    rpt << "\n" << "G::labelYellowColor = " << G::s(G::labelYellowColor);
    rpt << "\n" << "G::labelGreenColor = " << G::s(G::labelGreenColor);
    rpt << "\n" << "G::labelBlueColor = " << G::s(G::labelBlueColor);
    rpt << "\n" << "G::labelPurpleColor = " << G::s(G::labelPurpleColor);
    rpt << "\n" << "G::labelColors = " << G::s(G::labelColors);
    rpt << "\n" << "G::ratings = " << G::s(G::ratings);
    rpt << "\n";
    rpt << "\n" << "G::scrollBarThickness = " << G::s(G::scrollBarThickness);
    rpt << "\n" << "G::propertyWidgetMarginLeft = " << G::s(G::propertyWidgetMarginLeft);
    rpt << "\n" << "G::propertyWidgetMarginRight = " << G::s(G::propertyWidgetMarginRight);
    rpt << "\n";
    rpt << "\n" << "G::iconOpacity = " << G::s(G::iconOpacity);
    rpt << "\n" << "G::wheelSensitivity = " << G::s(G::wheelSensitivity);
    rpt << "\n" << "G::sliderAboveBelow = " << G::s(G::sliderAboveBelow);
    rpt << "\n" << "G::wheelSpinning = " << G::s(G::wheelSpinning);
    rpt << "\n";
    rpt << "\n" << "G::loadOnlyVisibleIcons = " << G::s(G::loadOnlyVisibleIcons);
    rpt << "\n" << "G::availableMemoryMB = " << G::s(G::availableMemoryMB.load());
    rpt << "\n" << "G::winnowMemoryBeforeCacheMB = " << G::s(G::winnowMemoryBeforeCacheMB);
    rpt << "\n" << "G::metaCacheMB = " << G::s(G::metaCacheMB);
    rpt << "\n";
    rpt << "\n" << "G::mode = " << G::s(G::mode);
    rpt << "\n" << "G::fileSelectionChangeSource = " << G::s(G::fileSelectionChangeSource);
    rpt << "\n" << "G::autoAdvance = " << G::s(G::autoAdvance);
    rpt << "\n";
    rpt << "\n" << "G::maxIconSize = " << G::s(G::maxIconSize);
    rpt << "\n" << "G::minIconSize = " << G::s(G::minIconSize);
    rpt << "\n" << "G::maxIconChunk = " << G::s(G::maxIconChunk);
    rpt << "\n";
    rpt << "\n" << "G::isModifyingDatamodel = " << G::s((bool)G::isModifyingDatamodel);
    rpt << "\n" << "G::ignoreScrollSignal = " << G::s(G::ignoreScrollSignal);
    rpt << "\n" << "G::resizingIcons = " << G::s(G::resizingIcons);
    rpt << "\n" << "G::isSlideShow = " << G::s(G::isSlideShow);
    rpt << "\n" << "G::isRunningColorAnalysis = " << G::s(G::isRunningColorAnalysis);
    rpt << "\n" << "G::isRunningStackOperation = " << G::s(G::isRunningStackOperation);
    rpt << "\n" << "G::isProcessingExportedImages = " << G::s(G::isProcessingExportedImages);
    rpt << "\n" << "G::isEmbellish = " << G::s(G::isEmbellish);
    rpt << "\n" << "color management = always on, sRGB->display path "
        << int(ICC::pathFor(QByteArray())) << " (0 none, 1 identity, 2 fast, 3 lcms)";
    rpt << "\n" << "G::combineRawJpg = " << G::s(G::combineRawJpg);
    rpt << "\n" << "combineRawJpg = " << G::s(combineRawJpg);
    rpt << "\n" << "G::modifySourceFiles = " << G::s(G::modifySourceFiles);
    rpt << "\n" << "G::backupBeforeModifying = " << G::s(G::backupBeforeModifying);
    rpt << "\n" << "G::autoAddMissingThumbnails = " << G::s(G::autoAddMissingThumbnails);
    rpt << "\n" << "G::renderVideoThumb = " << G::s(G::renderVideoThumb);
    rpt << "\n" << "G::isFilter = " << G::s(G::isFilter);
    rpt << "\n" << "G::isRemote = " << G::s(G::isRemote);
    rpt << "\n";
    rpt << "\n" << "G::isRunningBackgroundIngest = " << G::s(G::isRunningBackgroundIngest);
    rpt << "\n" << "G::ingestCount = " << G::s(G::ingestCount);
    rpt << "\n" << "G::ingestLastSeqDate = " << G::s(G::ingestLastSeqDate);
    rpt << "\n";
    rpt << "\n" << "G::isCopyingFiles = " << G::s(G::isCopyingFiles);
    rpt << "\n" << "G::stopCopyingFiles = " << G::s(G::stopCopyingFiles);
    rpt << "\n";
    rpt << "\n" << "G::isThreadTrackingOn = " << G::s(G::isThreadTrackingOn);
    rpt << "\n" << "G::showAllTableColumns = " << G::s(G::showAllTableColumns);
    rpt << "\n";
    rpt << "\n" << "G::copyCutFileList = " << G::s(G::copyCutFileList);
    rpt << "\n";
    rpt << "\n" << "isShift = " << G::s(isShiftOnOpen);
    rpt << "\n" << "ignoreSelectionChange = " << G::s(ignoreSelectionChange);
    rpt << "\n" << "lastPrefPage = " << G::s(lastPrefPage);
//    rpt << "\n" << "mouseClickScroll = " << G::s(mouseClickScroll);
    rpt << "\n" << "displayPhysicalHorizontalPixels = " << G::s(G::displayPhysicalHorizontalPixels);
    rpt << "\n" << "displayPhysicalVerticalPixels = " << G::s(G::displayPhysicalVerticalPixels);
    rpt << "\n" << "checkIfUpdate = " << G::s(checkIfUpdate);
    rpt << "\n" << "lastScopeWasLibrary = " << G::s(lastScopeWasLibrary);
    rpt << "\n" << "updateSkipVersion = " << updateSkipVersion;
    rpt << "\n" << "isRatingBadgeVisible = " << G::s(isRatingBadgeVisible);
    rpt << "\n" << "isIconNumberVisible = " << G::s(isIconNumberVisible);
    rpt << "\n" << "classificationBadgeInImageDiameter = " << G::s(classificationBadgeInImageDiameter);
    rpt << "\n" << "classificationBadgeSizeFactor = " << G::s(classificationBadgeSizeFactor);
    rpt << "\n" << "rememberLastDir = " << G::s(rememberLastDir);
    rpt << "\n" << "lastDir = " << G::s(lastDir);
    rpt << "\n" << "ingestRootFolder = " << G::s(ingestRootFolder);
    rpt << "\n" << "ingestRootFolder2 = " << G::s(ingestRootFolder2);
    rpt << "\n" << "pathTemplateSelected = " << G::s(pathTemplateSelected);
    rpt << "\n" << "pathTemplateSelected2 = " << G::s(pathTemplateSelected2);
    rpt << "\n" << "filenameTemplateSelected = " << G::s(filenameTemplateSelected);
    rpt << "\n" << "manualFolderPath = " << G::s(manualFolderPath);
    rpt << "\n" << "manualFolderPath2 = " << G::s(manualFolderPath2);
    rpt << "\n" << "combineRawJpg = " << G::s(combineRawJpg);
    rpt << "\n" << "autoIngestFolderPath = " << G::s(autoIngestFolderPath);
    rpt << "\n" << "autoEjectUsb = " << G::s(autoEjectUsb);
    rpt << "\n" << "integrityCheck = " << G::s(integrityCheck);
    rpt << "\n" << "isBackgroundIngest = " << G::s(isBackgroundIngest);
    rpt << "\n" << "isBackgroundIngestBeep = " << G::s(isBackgroundIngestBeep);
    rpt << "\n" << "ingestIncludeXmpSidecar = " << G::s(ingestIncludeXmpSidecar);
    rpt << "\n" << "backupIngest = " << G::s(backupIngest);
    rpt << "\n" << "gotoIngestFolder = " << G::s(gotoIngestFolder);
    rpt << "\n" << "lastIngestLocation = " << G::s(lastIngestLocation);
    rpt << "\n" << "slideShowDelay = " << G::s(slideShowDelay);
    rpt << "\n" << "slideShowRandom = " << G::s(isSlideShowRandom);
    rpt << "\n" << "slideShowWrap = " << G::s(isSlideShowWrap);
    rpt << "\n" << "cacheSizeMB = " << G::s(imageCache->getMaxMB());
    rpt << "\n" << "showCacheProgress = " << G::s(G::showCacheProgress);
    rpt << "\n" << "progressWidth = " << G::s(cacheBarProgressWidth);
    rpt << "\n" << "fullScreenDocks.isFolders = " << G::s(fullScreenDocks.isFolders);
    rpt << "\n" << "fullScreenDocks.isFavs = " << G::s(fullScreenDocks.isFavs);
    rpt << "\n" << "fullScreenDocks.isFilters = " << G::s(fullScreenDocks.isFilters);
    rpt << "\n" << "fullScreenDocks.isCatalog = " << G::s(fullScreenDocks.isCatalog);
    rpt << "\n" << "fullScreenDocks.isModule = " << G::s(fullScreenDocks.isModule);
    rpt << "\n" << "fullScreenDocks.isMetadata = " << G::s(fullScreenDocks.isMetadata);
    rpt << "\n" << "fullScreenDocks.isDevelop = " << G::s(fullScreenDocks.isDevelop);
    rpt << "\n" << "fullScreenDocks.isHistory = " << G::s(fullScreenDocks.isHistory);
    rpt << "\n" << "fullScreenDocks.isEmbellish = " << G::s(fullScreenDocks.isEmbellish);
    rpt << "\n" << "fullScreenDocks.isThumbs = " << G::s(fullScreenDocks.isThumbs);
    rpt << "\n" << "fullScreenDocks.isStatusBar = " << G::s(fullScreenDocks.isStatusBar);
    rpt << "\n" << "isNormalScreen = " << G::s(!isFullScreen());
    rpt << "\n" << "dm->primaryFolderPath = " << G::s(dm->primaryFolderPath());
    rpt << "\n" << "prevMode = " << G::s(prevMode);
    rpt << "\n" << "currentRow = " << G::s(dm->currentSfRow);
    rpt << "\n" << "scrollRow = " << G::s(scrollRow);
    // rpt << "\n" << "currentDmIdx = row" << G::s(currDmIdx.row()) << " col " << G::s(currDmIdx.column());
    rpt << "\n" << "modeChangeJustHappened = " << G::s(modeChangeJustHappened);
    rpt << "\n" << "justUpdatedBestFit = " << G::s(justUpdatedBestFit);
    rpt << "\n" << "sortColumn = " << G::s(sortColumn);
    rpt << "\n" << "showImageCount = " << G::s(showImageCount);
    rpt << "\n" << "G::isSlideShow = " << G::s(G::isSlideShow);
    rpt << "\n" << "copyOp = " << G::s(copyOp);
    rpt << "\n" << "isDragDrop = " << G::s(isDragDrop);
    rpt << "\n" << "dragDropFilePath = " << G::s(dragDropFilePath);
    rpt << "\n" << "dragDropFolderPath = " << G::s(dragDropFolderPath);
    rpt << "\n" << "maxThumbSpaceHeight = " << G::s(maxThumbSpaceHeight);
    rpt << "\n" << "pickMemSize = " << G::s(pickMemSize);
    rpt << "\n" << "ignoreDockResize = " << G::s(ignoreDockResize);
    rpt << "\n" << "wasThumbDockVisible = " << G::s(wasThumbDockVisible);
    rpt << "\n" << "workspaceChange = " << G::s(workspaceChange);
    rpt << "\n" << "isUpdatingState = " << G::s(isUpdatingState);
    rpt << "\n" << "isFilterChange = " << G::s(isFilterChange);
    rpt << "\n" << "simulateJustInstalled = " << G::s(simulateJustInstalled);
    rpt << "\n" << "isSettings = " << G::s(isSettings);
    rpt << "\n" << "isStressTest = " << G::s(G::isStressTest);
    rpt << "\n" << "hasGridBeenActivated = " << G::s(hasGridBeenActivated);
    rpt << "\n" << "isLeftMouseBtnPressed = " << G::s(isLeftMouseBtnPressed);
    rpt << "\n" << "isMouseDrag = " << G::s(isMouseDrag);
//    rpt << "\n" << "timeToQuit = " << G::s(timeToQuit);
    rpt << "\n" << "sortMenuUpdateToMatchTable = " << G::s(sortMenuUpdateToMatchTable);
    rpt << "\n" << "imageCacheFilePath = " << G::s(imageCacheFilePath);
    rpt << "\n" << "newScrollSignal = " << G::s(newScrollSignal);
    rpt << "\n" << "prevCentralView = " << G::s(prevCentralView);
    rpt << "\n" << "mouseOverFolder = " << G::s(mouseOverFolderPath);
    rpt << "\n" << "rating = " << G::s(rating);
    rpt << "\n" << "colorClass = " << G::s(colorClass);
    rpt << "\n" << "isPick = " << G::s(isPick);

    rpt << "\n\n" ;
    rpt << "\n" << "STYLESHEET css:";
    int n = 140;
    for (int i = 0; i < G::css.length(); i += n) {
        rpt << "\n" << G::css.mid(i, n);
    }
    rpt << "\n";
    return reportString;
}

QString MW::developDiagnostics()
{
/*
    A single snapshot of everything relevant to the Develop pipeline for the CURRENTLY
    SELECTED image: the operation-mode / raw-engine globals, the current file, the cached
    scene-linear WorkingImage base, the raw sensor-unpack info, the effective EditParams
    (Base + non-Base scopes), the crop/warp geometry, and the interactive develop caches
    (PMRID "Denoise raw" base + the resolved (k,b) noise-model tier, scene-linear re-decode
    guards, proxy / full-res render state, mask reference caches). Read-only -- builds the
    report from live state and touches no pixels.
*/
    if (G::isLogger) G::log("MW::developDiagnostics");
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);

    rpt << Utilities::centeredRptHdr('=', "Develop Diagnostics");
    rpt << "\n";

    /* One-line EditParams dump helper (only the fields that drive a pixel). */
    auto dumpParams = [&rpt](const EditParams &p, const QString &indent) {
        rpt << "\n" << indent << "isIdentity = " << G::s(p.isIdentity());
        rpt << "\n" << indent << "temp = " << G::s(p.temp) << "   tint = " << G::s(p.tint);
        rpt << "\n" << indent << "exposure = " << G::s(p.exposure)
            << "   contrast = " << G::s(p.contrast);
        rpt << "\n" << indent << "highlights = " << G::s(p.highlights)
            << "   shadows = " << G::s(p.shadows)
            << "   whites = " << G::s(p.whites) << "   blacks = " << G::s(p.blacks);
        rpt << "\n" << indent << "toneShadowCenter = " << G::s(p.toneShadowCenter)
            << "   toneCrossover = " << G::s(p.toneCrossover)
            << "   toneHighlightCenter = " << G::s(p.toneHighlightCenter);
        /* The whole curve set in its shared encoding -- empty when untouched. */
        rpt << "\n" << indent << "curves = "
            << G::s(ToneCurve::encode(p.curveN, p.curveX, p.curveY));
        rpt << "\n" << indent << "texture = " << G::s(p.texture)
            << "   dehaze = " << G::s(p.dehaze);
        rpt << "\n" << indent << "red = " << G::s(p.red) << "   green = " << G::s(p.green)
            << "   blue = " << G::s(p.blue);
        rpt << "\n" << indent << "hue = " << G::s(p.hue) << "   saturation = " << G::s(p.saturation)
            << "   luminance = " << G::s(p.luminance);
        rpt << "\n" << indent << "denoiseLuma (raw) = " << G::s(p.denoiseLuma)
            << "   denoiseChroma (raw) = " << G::s(p.denoiseChroma)
            << "   (-1 = unset: remembered " << G::s(G::denoiseLumaDefault) << " / "
            << G::s(G::denoiseChromaDefault) << ")"
            << "   denoiseRaw = " << (p.denoiseRaw < 0 ? "unset (follows Auto run)"
                                                       : (p.denoiseRaw ? "on" : "off"));
        rpt << "\n" << indent << "localDenoiseLuma = " << G::s(p.localDenoiseLuma)
            << "   localDenoiseChroma = " << G::s(p.localDenoiseChroma);
        rpt << "\n" << indent << "kaleidoSegments = " << G::s(p.kaleidoSegments)
            << "   centre = " << G::s(p.kaleidoX) << ", " << G::s(p.kaleidoY)
            << "   angle = " << G::s(p.kaleidoAngle)
            << "   source = " << G::s(p.kaleidoSource)
            << "   type = " << G::s(p.kaleidoType)
            << "   vertex = " << G::s(p.kaleidoVertex)
            << "   radius = " << G::s(p.kaleidoRadius)
            << "   invert = " << G::s(p.kaleidoInvert)
            << "   wrap = " << G::s(p.kaleidoWrap)
            << "   nest = " << G::s(p.kaleidoNest)
            << "   group = " << G::s(p.kaleidoGroup)
            << "   tile = " << G::s(p.kaleidoTile)
            << "   flute = " << G::s(p.kaleidoFlute)
            << "   bend = " << G::s(p.kaleidoBend)
            << "   shade = " << G::s(p.kaleidoShade);
        rpt << "\n" << indent << "blurType = " << G::s(p.blurType)
            << "   blurAmount = " << G::s(p.blurAmount)
            << "   angle = " << G::s(p.blurAngle)
            << "   centre = " << G::s(p.blurX) << ", " << G::s(p.blurY)
            << "   size = " << G::s(p.blurSize) << "   feather = " << G::s(p.blurFeather);
        rpt << "\n" << indent << "ortonOpacity = " << G::s(p.ortonOpacity)
            << "   size = " << G::s(p.ortonSize)
            << "   brightness = " << G::s(p.ortonBrightness);
        rpt << "\n" << indent << "lensBlurAmount = " << G::s(p.lensBlurAmount)
            << "   focus = " << G::s(p.lensBlurFocus)
            << "   range = " << G::s(p.lensBlurRange)
            << "   shape = " << G::s(p.lensBlurShape)
            << "   boost = " << G::s(p.lensBlurBoost)
            << "   refine = " << G::s(p.lensBlurRefine);
    };
    auto dims = [](const std::shared_ptr<const WorkingImage> &w) -> QString {
        return w ? QString("%1 x %2").arg(w->width).arg(w->height) : QString("(none)");
    };

    /* Trailing section: every folder holding on-disk devPreviews. Appended by both
       return paths, so it is reported even when no image is selected -- it describes
       the cache, not the current image. */
    auto dumpDevPreviewFolders = [&rpt]() {
        DevPreviewCache &c = DevPreviewCache::instance();
        const QList<DevPreviewCache::FolderStat> folders = c.folderStats();
        auto mb = [](qint64 b) {
            return QString::number(double(b) / (1024.0 * 1024.0), 'f', 1) + " MB";
        };
        rpt << "\n" << Utilities::centeredRptHdr('-', "Folders with cached devPreviews");
        rpt << "\n" << "  cache dir = " << c.cacheDir();
        rpt << "\n" << "  total = " << G::s(c.count()) << " previews in "
            << G::s((int)folders.count()) << " folders   (" << mb(c.totalBytes())
            << " of " << mb(c.maxBytes()) << " cap)";
        /*  WHAT THE HOUSEKEEPING DID THIS SESSION. The three orphan layers run once, off
            the GUI thread, after the first folder load, and until this line there was no
            way to tell whether they had run at all -- a stray payload is not a row, so it
            appears in none of the totals above and shows up only as a cache folder
            larger than the cache says it is. */
        rpt << "\n" << "  housekeeping = " << G::s(c.lastReaped())
            << " demoted rows reaped, " << G::s(c.lastStrays())
            << " stray files removed, " << G::s(c.lastLostRows())
            << " rows with no file dropped";
        if (folders.isEmpty()) {
            rpt << "\n" << "  (no cached devPreviews)";
        }
        for (const DevPreviewCache::FolderStat &f : folders) {
            rpt << "\n" << "  " << f.folder;
            rpt << "\n" << "      previews = " << G::s(f.count)
                << "   live = " << G::s(f.live)
                << "   size = " << mb(f.bytes)
                << (!f.mounted
                        ? "   (volume not mounted -- not swept, so live is unverified)"
                        : f.live < f.count
                              ? "   (missing source images -- deleted or replaced)"
                              : "");
        }
        rpt << "\n";
    };

    // OPERATION MODE / RAW ENGINE
    rpt << "\n" << "OPERATION MODE";
    rpt << "\n" << "  G::operationMode = "
        << (G::operationMode == G::OperationMode::Develop ? "Develop" : "Preview");
    rpt << "\n" << "  G::useRaw = " << G::s(G::useRaw);
    rpt << "\n" << "  default raw renderer = " << RawRender::defaultChoice().label()
        << "   (G::decodeRawEngine; each image may choose its own -- Develop/rawrender.h)";
    rpt << "\n" << "  decode quality = "
        << (RawRender::quality() == RawRender::Quality::Better ? "Better" : "Faster")
        << "   Assess = " << (decodeAssess ? "on" : "off")
        << "   (the Raw panel's Decode row; Winnow engine only)";
    rpt << "\n";

    /* PROBES: the switches defined together in global.cpp. Reported as one block so a
       build running with tracing on is obvious here. */
    rpt << "\n" << "PROBES";
    rpt << "\n" << "  G::isPerfProbe = " << G::s(G::isPerfProbe);
    rpt << "\n" << "  G::isIngestProbe = "
        << G::s(G::isIngestProbe.load(std::memory_order_relaxed));
    rpt << "\n" << "  G::isPanelProbe = "
        << G::s(G::isPanelProbe.load(std::memory_order_relaxed));
    rpt << "\n" << "  G::isReportDevelopTime = " << G::s(G::isReportDevelopTime);
    rpt << "\n" << "  G::isCopyPathProbe = " << G::s(G::isCopyPathProbe);
    rpt << "\n" << "  G::isWheelProbe = " << G::s(G::isWheelProbe);
    rpt << "\n";

    const QString fPath = dm ? dm->currentKey : QString();

    // CURRENT IMAGE
    rpt << "\n" << "CURRENT IMAGE";
    rpt << "\n" << "  currentKey = " << (fPath.isEmpty() ? "(none)" : fPath);
    if (fPath.isEmpty()) {
        rpt << "\n" << "  (no image selected -- nothing further to report)";
        rpt << "\n";
        dumpDevPreviewFolders();
        return reportString;
    }
    rpt << "\n" << "  isFileRaw = " << G::s(isFileRaw(fPath));
    rpt << "\n" << "  currentIsVideo = " << G::s(currentIsVideo());
    rpt << "\n" << "  ISO = " << G::s(currentImageIso());
    rpt << "\n" << "  Camera model = "
        << dm->sf->index(dm->currentSfRow, G::CameraModelColumn).data().toString();

    /* WHICH FILE IN THE PREVIEW CACHE IS THIS IMAGE'S? Payloads are named by index row id
       in hex ("537.jpg"), so the mapping is otherwise invisible without querying index.db
       by hand -- and picking the wrong file by eye is easy. The PIXEL SIZE is the point
       of reporting it: a devPreview is meant to be full sensor resolution, and one that
       comes back at the file's embedded-preview size (1024 px wide for an Adobe DNG) says
       the render behind it was not the sensor decode. Read from the JPEG header only.
       This is the mapping, NOT a cache hit: no recipe hash is checked here, so a listed
       file may still be stale for the recipe in force -- DEVELOP PREVIEW below answers
       that. A row naming a file that no longer exists is reported as missing rather than
       hidden, since that is itself worth seeing. */
    const QString devPrevPath = DevPreviewCache::instance().payloadPath(fPath);
    rpt << "\n" << "  devPreview = "
        << (devPrevPath.isEmpty() ? "(none in cache index)" : devPrevPath);
    if (!devPrevPath.isEmpty()) {
        QFileInfo pfi(devPrevPath);
        if (!pfi.exists()) {
            rpt << "\n" << "    (indexed, but the file is MISSING from the cache folder)";
        }
        else {
            const QSize sz = QImageReader(devPrevPath).size();
            rpt << "\n" << "    " << G::s(sz.width()) << " x " << G::s(sz.height())
                << "   " << QString::number(pfi.size() / 1048576.0, 'f', 2) << " MB";
            /* Compare against the sensor, so "is this full size?" needs no arithmetic. */
            RawSensorInfo ri;
            dm->fPathRawInfoGet(fPath, ri);
            if (ri.isRaw && ri.width > 0) {
                const int sensorEdge = qMax(ri.width, ri.height);
                const int prevEdge = qMax(sz.width(), sz.height());
                rpt << "   sensor " << G::s(ri.width) << " x " << G::s(ri.height);
                if (prevEdge * 2 < sensorEdge)
                    rpt << "  <-- FAR SMALLER THAN THE SENSOR (built from the embedded "
                           "preview, not the raw decode?)";
            }
        }
    }
    rpt << "\n";

    // DEVELOP BASE (cached scene-linear WorkingImage)
    const RawRender::Choice render = rawRenderFor(fPath);
    auto work = WorkingImageCache::instance().get(fPath, render.tag());
    rpt << "\n" << "DEVELOP BASE (WorkingImageCache pre-develop image)";
    rpt << "\n" << "  raw renderer = " << render.label()
        << (rawRenderFor(fPath) == RawRender::defaultChoice() ? "" : "  (this image's own)")
        << "   tag = " << render.tag();
    rpt << "\n" << "  cached = " << (work ? "yes" : "no");
    if (work) {
        const double mb = double(work->rgb.size() * sizeof(float)) / (1024.0 * 1024.0);
        rpt << "\n" << "  dimensions = " << dims(work);
        rpt << "\n" << "  sceneReferred = " << G::s(work->sceneReferred)
            << (work->sceneReferred ? "  (scene-linear sensor decode -- correct for Develop)"
                                    : "  (DISPLAY-REFERRED fallback -- develop is editing the tone-mapped image)");
        rpt << "\n" << "  white = " << G::s(work->white);
        rpt << "\n" << "  rgb floats = " << G::s((int)work->rgb.size())
            << "   (~" << QString::number(mb, 'f', 1) << " MB)";
        rpt << "\n" << "  isValid = " << G::s(work->isValid());
    }
    rpt << "\n";

    // RAW SENSOR INFO
    if (isFileRaw(fPath)) {
        RawSensorInfo ri;
        dm->fPathRawInfoGet(fPath, ri);
        rpt << "\n" << "RAW SENSOR INFO (rawInfo, from metadata read)";
        rpt << "\n" << "  isValid = " << G::s(ri.isValid())
            << "   isRaw = " << G::s(ri.isRaw);
        rpt << "\n" << "  active area = " << G::s(ri.width) << " x " << G::s(ri.height);
        rpt << "\n" << "  bitsPerSample = " << G::s(ri.bitsPerSample)
            << "   compression = " << G::s(ri.compression)
            << "   samplesPerPixel = " << G::s(ri.samplesPerPixel);
        rpt << "\n" << "  stripOffset = " << G::s((int)ri.stripOffset)
            << "   stripLength = " << G::s((int)ri.stripLength);
        rpt << "\n" << "  white = " << G::s((int)ri.white)
            << "   black = [" << G::s((int)ri.black[0]) << ", " << G::s((int)ri.black[1])
            << ", " << G::s((int)ri.black[2]) << ", " << G::s((int)ri.black[3]) << "]";
        rpt << "\n" << "  cfaPlaneColor = [" << G::s((int)ri.cfaPlaneColor[0])
            << ", " << G::s((int)ri.cfaPlaneColor[1]) << ", " << G::s((int)ri.cfaPlaneColor[2])
            << ", " << G::s((int)ri.cfaPlaneColor[3]) << "]  (0=R 1=G 2=B)";
        rpt << "\n" << "  hasColorMatrix = " << G::s(ri.hasColorMatrix);
        rpt << "\n";
    }

    // EDIT PARAMS (Global + masks) + GEOMETRY
    DevelopProperties::StackRenderJob mj = developProperties->stackJob();
    rpt << "\n" << "DEVELOP EDIT PARAMS -- Global scope (applied to the whole image)";
    dumpParams(mj.global, "  ");
    rpt << "\n";
    rpt << "\n" << "MASKS (enabled, in order) = " << G::s((int)mj.scopes.size());
    for (int i = 0; i < mj.scopes.size(); ++i) {
        const DevelopProperties::StackRenderJob::Scope &L = mj.scopes.at(i);
        rpt << "\n" << "  Mask " << G::s(i + 1) << ": components = " << G::s((int)L.components.size())
            << "   combine = " << G::s(L.combine)
            << (L.components.isEmpty() ? "   (no components -> whole image)" : "");
        dumpParams(L.params, "    ");
    }
    rpt << "\n";
    const Geometry &g = mj.geometry;
    rpt << "\n" << "GEOMETRY (crop / straighten / warp -- applied last, then kaleidoscopes)";
    rpt << "\n" << "  isIdentity = " << G::s(g.isIdentity()) << "   show = " << G::s(g.show);
    rpt << "\n" << "  crop = x " << G::s(g.cropX) << "  y " << G::s(g.cropY)
        << "  w " << G::s(g.cropW) << "  h " << G::s(g.cropH)
        << "  aspect " << G::s(g.cropAspect);
    rpt << "\n" << "  straighten = " << G::s(g.straighten) << " deg"
        << "   hasWarp = " << G::s(g.hasWarp) << "   fillCanvas = " << G::s(g.fillCanvas);
    rpt << "\n";

    // DENOISE / PMRID CACHE STATE
    rpt << "\n" << "DENOISE 'RAW' (PMRID) CACHE STATE";
    rpt << "\n" << "  Global denoiseLuma/Chroma = " << G::s(mj.global.denoiseLuma)
        << " / " << G::s(mj.global.denoiseChroma)
        << "   denoiseRaw = " << (mj.global.denoiseRaw < 0
                                      ? "unset" : (mj.global.denoiseRaw ? "on" : "off"))
        << "   wanted = " << G::s(mj.global.wantsDenoiseRaw(G::autoRunDenoise))
        << (!RawRender::resolve(mj.global).apple
                ? "" : "   (inert: PMRID needs the CFA mosaic, not available on the Apple engine)");
    rpt << "\n" << "  developDenoised = " << dims(developDenoised)
        << "   key = " << (developDenoisedKey.isEmpty() ? "(clean)" : developDenoisedKey);
    rpt << "\n" << "  developPmridFull = " << dims(developPmridFull)
        << "   key = " << (developPmridKey.isEmpty() ? "(none)" : developPmridKey);
    rpt << "\n" << "  PmridCache = " << G::s(PmridCache::instance().count()) << " entries, "
        << G::s(int(PmridCache::instance().currentBytes() / (1024 * 1024))) << " MB"
        << "   this image = "
        << (PmridCache::instance().get(
                fPath, currentImageIso(), RawRender::qualityKey(RawRender::quality()))
                ? "cached" : "no");
    rpt << "\n" << "  developDenoiseInFlightKey = "
        << (developDenoiseInFlightKey.isEmpty() ? "(idle)" : developDenoiseInFlightKey);
    /* Noise model (k,b): the PMRID::resolveKB tier that produced the CURRENT image's base
       (snapshot keyed to developPmridKey, so it is never stale) -- the first thing to
       check if a file denoises wrong. Shown only while developPmridFull is this image. */
    const bool resCurrent = !developPmridResSource.isEmpty() &&
                            developPmridKey.startsWith(fPath + "|");
    if (resCurrent) {
        rpt << "\n" << "  noise model: source = " << developPmridResSource
            << "   k = " << G::s(developPmridResK) << "   b = " << G::s(developPmridResB)
            << "   DNG NoiseProfile = " << (developPmridResHadNP ? "yes" : "no");
    } else {
        rpt << "\n" << "  noise model = (no current PMRID base -- not yet run/rebuilt "
                       "for this image)";
    }
    /* Where the last denoise spent its time (session-wide, may be another image: the
       file name is in the line). */
    rpt << "\n" << "  last " << RawFormat::LastDenoiseTiming().Summary();
    rpt << "\n" << "    " << RawFormat::LastDenoiseTiming().pmrid.Summary();
    rpt << "\n";

    // SCENE-LINEAR RE-DECODE + RENDER STATE
    rpt << "\n" << "RENDER / DECODE STATE";
    rpt << "\n" << "  developWorkInFlight = "
        << (developWorkInFlight.isEmpty() ? "(idle)" : developWorkInFlight);
    rpt << "\n" << "  developWorkTriedPath = "
        << (developWorkTriedPath.isEmpty() ? "(none)" : developWorkTriedPath)
        << (developWorkTriedPath == fPath
                ? "   <-- THIS image: scene-linear decode was tried and gave no result (using fallback base)"
                : "");
    rpt << "\n" << "  developParamsGen = " << G::s((int)developParamsGen);
    rpt << "\n" << "  developFullResInFlight = " << G::s(developFullResInFlight);
    rpt << "\n" << "  developProxy = " << dims(developProxy)
        << "   path = " << (developProxyPath.isEmpty() ? "(none)" : developProxyPath);
    rpt << "\n";

    // RENDER VERIFICATION (did the develop pipeline actually change pixels?)
    rpt << "\n" << "RENDER VERIFICATION";

    /* Axis 1: the DISPLAY vs the Preview (embedded) image -- confirms the decode change
       (demosaic) and/or edits altered pixels. Populates on entering Develop, edited or
       not. */
    rpt << "\n" << "  [A] Develop display vs Preview (embedded) -- captured on Develop entry";
    if (developVerifyVsPreviewPath.isEmpty() || developVerifyVsPreviewMaxAbs < 0) {
        rpt << "\n" << "      not run"
            << (developVerifyPreviewBaseline.isNull()
                    ? " (no Preview baseline -- enter Develop from Preview with an image shown)"
                    : " (waiting for the Develop display to render)");
    }
    else {
        const bool stale = (developVerifyVsPreviewPath != fPath);
        rpt << "\n" << "      ran on = " << developVerifyVsPreviewPath
            << (stale ? "   (STALE: not the current image)" : "");
        rpt << "\n" << "      max abs pixel diff (0..255) = " << G::s(developVerifyVsPreviewMaxAbs)
            << (developVerifyVsPreviewMaxAbs > 0
                    ? "   -> PIXELS CHANGED vs Preview (decode/demosaic and/or edits took effect)"
                    : "   -> identical to Preview");
        rpt << "\n" << "      mean abs pixel diff = " << QString::number(developVerifyVsPreviewMeanAbs, 'f', 4);
        if (developVerifyVsPreviewMaxAbs == 0 && isFileRaw(fPath) && G::useRaw)
            rpt << "\n" << "      WARNING: a raw in Edit=Raw is pixel-identical to the embedded preview"
                        << " -- the demosaic/decode did not take effect.";
    }

    /* Axis 2: the recipe vs the un-developed base -- isolates whether the EDITS/denoise
       changed the demosaiced base. Populates on the last full-res settle (edited
       renders). */
    rpt << "\n" << "  [B] recipe vs un-developed base -- last full-res settle";
    if (developVerifyPath.isEmpty() || developVerifyMaxAbs < 0) {
        rpt << "\n" << "      not run yet (settle a full-res render with edits to populate)";
    }
    else {
        const bool stale = (developVerifyPath != fPath);
        rpt << "\n" << "      ran on = " << developVerifyPath << (stale ? "   (STALE: not the current image)" : "");
        rpt << "\n" << "      recipe identity (no non-geometry edits) = " << G::s(developVerifyRecipeIdentity);
        rpt << "\n" << "      geometry active (crop/warp) = " << G::s(developVerifyGeometryActive);
        rpt << "\n" << "      max abs pixel diff (0..255) = " << G::s(developVerifyMaxAbs)
            << (developVerifyMaxAbs > 0 ? "   -> PIXELS CHANGED (recipe is affecting the base)"
                                        : "   -> NO CHANGE (render is pixel-identical to the un-developed base)");
        rpt << "\n" << "      mean abs pixel diff = " << QString::number(developVerifyMeanAbs, 'f', 4);
        if (developVerifyMaxAbs == 0 && !developVerifyRecipeIdentity)
            rpt << "\n" << "      WARNING: a non-identity recipe produced NO pixel change -- an edit is being dropped.";
    }
    rpt << "\n";

    // MASK REFERENCE CACHES
    rpt << "\n" << "MASK REFERENCE CACHES (path currently registered)";
    rpt << "\n" << "  range  = " << (developRangeRefPath.isEmpty()   ? "(none)" : developRangeRefPath);
    rpt << "\n" << "  subject= " << (developSubjectRefPath.isEmpty() ? "(none)" : developSubjectRefPath);
    rpt << "\n" << "  sky    = " << (developSkyRefPath.isEmpty()     ? "(none)" : developSkyRefPath);
    rpt << "\n" << "  depth  = " << (developDepthRefPath.isEmpty()   ? "(none)" : developDepthRefPath);
    rpt << "\n" << "  shapes = " << (developShapeRefPath.isEmpty()   ? "(none)" : developShapeRefPath);
    rpt << "\n" << "  object = " << (developObjectImagePath.isEmpty()? "(none)" : developObjectImagePath);
    rpt << "\n";

    /* AUTO-MASK PROBE (Develop/aimaskprobe.h): take this while a just-made Subject/Sky
       mask shows nothing -- BEFORE leaving the image, which heals it. */
    rpt << "\n" << "AUTO-MASK PROBE (take before leaving the image)";
    {
        const QString cur = dm->currentKey;
        rpt << "\n" << "  dm->currentKey        = " << cur;
        rpt << "\n" << "  dock currentPath      = "
            << (developProperties ? developProperties->currentPath() : QString("(no dock)"))
            << (developProperties && developProperties->currentPath() != cur ? "   <-- DIFFERS" : "");
        rpt << "\n" << "  imageView path        = "
            << (imageView ? imageView->currentImagePath : QString("(none)"))
            << (imageView && imageView->currentImagePath != cur ? "   <-- DIFFERS" : "");
        if (auto r = SubjectMask::getRef(cur))
            rpt << "\n" << "  subject ref           = " << r->w << "x" << r->h
                << " valid=" << G::s(r->valid()) << " noSubject=" << G::s(r->noSubject)
                << " noBackground=" << G::s(r->noBackground);
        else rpt << "\n" << "  subject ref           = (none for current key)";
        if (auto r = SkyMask::getRef(cur))
            rpt << "\n" << "  sky ref               = " << r->w << "x" << r->h
                << " valid=" << G::s(r->valid()) << " noSky=" << G::s(r->noSky);
        else rpt << "\n" << "  sky ref               = (none for current key)";
        if (auto r = DepthMask::getRef(cur))
            rpt << "\n" << "  depth ref             = " << r->w << "x" << r->h
                << " valid=" << G::s(r->valid());
        else rpt << "\n" << "  depth ref             = (none for current key)";
        if (auto r = LightMask::getRef(cur))
            rpt << "\n" << "  shapes ref            = " << r->w << "x" << r->h
                << " valid=" << G::s(r->valid()) << " degrees=" << r->degrees
                << " distances=" << G::s(r->hasDistances()) << " focal=" << r->focal;
        else rpt << "\n" << "  shapes ref            = (none for current key)";
        {
            QMutexLocker lk(&SubjectMask::refMutex());
            rpt << "\n" << "  subject store keys    = " << SubjectMask::refStore().size();
        }
        rpt << "\n" << "  lens geometry key     = [" << developLensGeomKeys.value(cur) << "]";
        if (developProperties) {
            rpt << "\n" << "  active scope          = " << developProperties->activeScopeNumber()
                << "   maskOverlayActive=" << G::s(developProperties->maskOverlayActive());
            const QVector<MaskComponent> comps = developProperties->activeScopeComponents();
            for (int i = 0; i < comps.size(); ++i) {
                const MaskComponent &m = comps.at(i);
                rpt << "\n" << "    component " << i << ": tool=" << m.tool << " op=" << m.op
                    << " enabled=" << G::s(m.enabled) << " inverted=" << G::s(m.inverted)
                    << " feather=" << m.feather << " params=" << m.paramsJson.size() << " chars";
            }
            const auto job = developProperties->stackJob();
            rpt << "\n" << "  render job scopes     = " << job.scopes.size()
                << "  (identity scopes are dropped from the job)";
            for (int i = 0; i < job.scopes.size(); ++i) {
                QStringList tools;
                for (const MaskComponent &m : job.scopes.at(i).components)
                    tools << QString::number(m.tool);
                rpt << "\n" << "    job scope " << i << ": tools [" << tools.join(',')
                    << "] opacity=" << job.scopes.at(i).opacity;
            }
        }
        if (imageView)
            rpt << "\n" << "  mask tint visible     = " << G::s(imageView->maskTintVisible());
        rpt << "\n" << "  developProxyPath      = " << developProxyPath
            << (developProxyPath != cur ? "   <-- not current" : "");
        rpt << "\n" << "  events (oldest first):\n" << AiMaskProbe::dump();
    }

    // FOLDERS WITH CACHED DEVPREVIEWS
    dumpDevPreviewFolders();

    return reportString;
}

void MW::diagnosticsDevelop() {diagnosticsReport(this->developDiagnostics(), "Winnow Diagnostics: Develop");}
void MW::diagnosticsMain() {diagnosticsReport(this->diagnostics(), "Winnow Diagnostics: MainWindow");}
void MW::diagnosticsSelection() {diagnosticsReport(sel->diagnostics(), "Winnow Diagnostics: Selection");}
void MW::diagnosticsWorkspaces() {diagnosticsReport(this->reportWorkspaces(), "Winnow Diagnostics: WorkSpaces");}
void MW::diagnosticsGridView() {diagnosticsReport(gridView->diagnostics(), "Winnow Diagnostics: GridView");}
void MW::diagnosticsThumbView() {diagnosticsReport(thumbView->diagnostics(), "Winnow Diagnostics: ThumbView");}
void MW::diagnosticsImageView() {diagnosticsReport(imageView->diagnostics(), "Winnow Diagnostics: ImageView");}
void MW::diagnosticsInfoView() {} // dummy for now
void MW::diagnosticsTableView() {} // dummy for now
void MW::diagnosticsCompareView() {} // dummy for now
void MW::diagnosticsMetadata() {
    dm->imMetadata(dm->currentKey, true);
    ReportDialog *dlg = new ReportDialog(this);
    dlg->setReport("Winnow Diagnostics: Metadata",
                   metadata->diagnostics(dm->currentSourcePath()));
    fitDiagnostics(dlg, dlg->browser());
    // 1700 px wide, or the screen width if the screen is narrower
    int w = qMin(1700, screen()->availableGeometry().width());
    dlg->resize(w, dlg->height());
    openWindows.append(dlg);
    dlg->show();
    dlg->setFocus();
}
void MW::diagnosticsXMP() {} // dummy for now
void MW::diagnosticsMetadataCache() {diagnosticsReport(metaRead->diagnostics(), "Winnow Diagnostics: MetaRead");}
void MW::diagnosticsImageCache()
{
    // on the ImageCache thread: the report reads its queue and target range
    ImageCache *ic = imageCache;
    diagnosticsReport(ic->fromCacheThread([ic] { return ic->diagnostics(); }),
                      "Winnow Diagnostics: ImageCache");
}

void MW::diagnosticsMemory()
{
    if (G::isLogger) G::log("MW::diagnosticsMemory");

    // Walk the DataModel splitting icon bytes from the rest. Icons are stored
    // as QIcon at column 0 with Qt::DecorationRole (DataModel::setIcon /
    // setIcon1). All other roles and columns are treated as metadata.
    qint64 iconBytes = 0;
    qint64 metaBytes = 0;
    int    iconRowCount = 0;
    const int rows = dm->rowCount();
    const int cols = dm->columnCount();
    QHash<int, QByteArray> roles = dm->roleNames();
    QList<int> roleKeys = roles.keys();
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            QModelIndex dmIdx = dm->index(row, col);
            for (int role : roleKeys) {
                QVariant data = dm->data(dmIdx, role);
                if (data.isNull()) continue;
                quint64 b = Utilities::qvariantBytes(data);
                if (role == Qt::DecorationRole) {
                    iconBytes += b;
                    if (col == 0 && b > 0) ++iconRowCount;
                } else {
                    metaBytes += b;
                }
            }
        }
    }

    // Refresh OS-side memory stats so the report is current, not from startup.
#ifdef Q_OS_MAC
    Mac::availableMemory();
#elif defined(Q_OS_WIN)
    Win::availableMemory();
#elif defined(Q_OS_LINUX)
    Linux::availableMemory();
#endif

    quint64 totalRamMB = 0;
    int pressureLevel = -1;
#ifdef Q_OS_MAC
    totalRamMB = static_cast<quint64>(Mac::totalMemoryMB());
    pressureLevel = Mac::memoryPressureLevel();
#elif defined(Q_OS_WIN)
    totalRamMB = Win::totalMemoryMB();
#elif defined(Q_OS_LINUX)
    totalRamMB = Linux::totalMemoryMB();
#endif

    const quint64 mb           = 1024ull * 1024ull;
    const quint64 iconMB       = static_cast<quint64>(iconBytes) / mb;
    const quint64 metaMB       = static_cast<quint64>(metaBytes) / mb;
    const quint64 imageCacheMB = imageCache ? imageCache->getImCacheSize() : 0;
    const quint64 footprintMB  = G::processFootprintMB();
    const quint64 accountedMB  = iconMB + metaMB + imageCacheMB;
    const qint64  otherMB      = static_cast<qint64>(footprintMB) - static_cast<qint64>(accountedMB);

    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << Utilities::centeredRptHdr('=', "Memory Diagnostics", 80);
    rpt << "\n";

    rpt << "\n" << "Host";
    rpt << "\n" << "  Total physical RAM      = " << totalRamMB << " MB";
    rpt << "\n" << "  Available memory        = " << G::availableMemoryMB << " MB";
    if (pressureLevel >= 0) {
        const char *pStr = pressureLevel == 0 ? "Normal"
                         : pressureLevel == 1 ? "Warning"
                                              : "Critical";
        rpt << "\n" << "  Memory pressure         = " << pStr
            << " (" << pressureLevel << ")";
    }

    rpt << "\n";
    rpt << "\n" << "Process";
    rpt << "\n" << "  phys_footprint          = " << footprintMB << " MB";
    rpt << "\n" << "  memoryAbortMB cap       = " << G::memoryAbortMB << " MB";
    rpt << "\n" << "  memoryOverrunFlag       = "
        << (G::memoryOverrunFlag.load(std::memory_order_relaxed) ? "TRUE" : "false");
    if (G::memoryAbortMB > 0) {
        const double pct = 100.0 * footprintMB / G::memoryAbortMB;
        rpt << "\n" << "  Footprint vs cap        = "
            << QString::number(pct, 'f', 1) << "%";
    }
    if (totalRamMB > 0) {
        const double pct = 100.0 * footprintMB / totalRamMB;
        rpt << "\n" << "  Footprint vs total RAM  = "
            << QString::number(pct, 'f', 1) << "%";
    }

    rpt << "\n";
    rpt << "\n" << "Breakdown (MB)";
    rpt << "\n" << "  DataModel (excl. icons) = " << metaMB;
    rpt << "\n" << "  DataModel icons         = " << iconMB
        << "  (" << iconRowCount << " rows)";
    rpt << "\n" << "  ImageCache              = " << imageCacheMB;
    rpt << "\n" << "  Sum accounted           = " << accountedMB;
    rpt << "\n" << "  Other (footprint - acc) = " << otherMB
        << "   <- Qt widgets, decoders, OS overhead, etc.";

    rpt << "\n";
    rpt << "\n" << "DataModel";
    rpt << "\n" << "  Rows                    = " << rows;
    rpt << "\n" << "  Columns                 = " << cols;
    rpt << "\n" << "  bytesUsed (running)     = " << dm->bytesUsed
        << " (" << (dm->bytesUsed / mb) << " MB)";
    rpt << "\n" << "  metaCacheMB estimate    = " << G::metaCacheMB << " MB";
    rpt << "\n" << "  iconChunkSize           = " << dm->iconChunkSize;
    rpt << "\n" << "  queuedReaderEvents      = "
        << dm->queuedReaderEvents.load(std::memory_order_relaxed);

    rpt << "\n";
    rpt << "\n" << "ImageCache";
    if (imageCache) {
        rpt << "\n" << "  currMB                  = " << imageCacheMB << " MB";
        rpt << "\n" << "  maxMB                   = " << imageCache->getMaxMB() << " MB";
        rpt << "\n" << "  maxMBCeiling            = " << imageCache->getMaxMBCeiling() << " MB";
        rpt << "\n" << "  autoMaxMB               = "
            << (imageCache->getAutoMaxMB() ? "true" : "false");
        rpt << "\n" << "  autoStrategy            = " << imageCache->getAutoStrategy();
        rpt << "\n" << "  isRunning               = "
            << (imageCache->isRunning() ? "true" : "false");
    } else {
        rpt << "\n" << "  (not constructed)";
    }
    rpt << "\n";

    diagnosticsReport(reportString, "Winnow Diagnostics: Memory");
}

void MW::diagnosticsDataModel() {diagnosticsReport(dm->diagnostics(), "Winnow Diagnostics: Data Model");}
void MW::diagnosticsDataModelAllRows() {diagnosticsReport(dm->diagnosticsAllRows(), "Winnow Diagnostics: Data Model All Rows");}

void MW::diagnosticsBlankRows()
{
/*
    Help > Diagnostics > Blank thumbnail report: write the RowTrail of every row that
    has no thumbnail RIGHT NOW to <AppData>/Log/blank_rows.txt. The automatic checks
    (MW::checkBlankRows) only look at fixed moments after a load; this is for a blank
    seen at any other time. A blank cell cannot be selected, so Current Row
    Diagnostics cannot reach it. Scans every row in the proxy, ignoring load state
    and the once-per-session filter.
*/
    if (!dm || !dm->sf) return;
    QStringList blank;
    const int sfCount = dm->sf->rowCount();
    for (int sfRow = 0; sfRow < sfCount; ++sfRow) {
        if (!isBlankThumbRow(sfRow)) continue;
        const QString fPath =
            dm->sf->index(sfRow, G::PathColumn).data(G::KeyRole).toString();
        if (!fPath.isEmpty()) blank << fPath;
        if (blank.size() >= 200) break;
    }
    const int n = blank.isEmpty() ? 0 : writeBlankRowReport("manual report", blank);
    if (n == 0) G::popup->showPopup("No blank thumbnails found", 2000);
    else G::popup->showPopup(QString("%1 blank thumbnail(s) written to "
                                     "Log/blank_rows.txt").arg(n), 3000);
}
void MW::diagnosticsColors()
{
/*
    EVERY COLOR IN G::, drawn in itself: its name and a sample line in the color on the
    app background, a swatch, and its value and purpose. The values are the CURRENT
    theme's -- many are derived from the background shade in widgetcss.cpp, so the
    report changes with Preferences > Appearance. The list mirrors the extern QColor
    declarations in Main/global.h: a new color there belongs here too.
*/
    if (G::isLogger) G::log("MW::diagnosticsColors");
    struct Entry { const char *name; const QColor *color; const char *purpose; };
    static const Entry entries[] = {
        {"textColor", &G::textColor, "grey, text"},
        {"darktextColor", &G::darktextColor, "grey, text - 40"},
        {"backgroundColor", &G::backgroundColor, "app background (Preferences background shade)"},
        {"disabledColor", &G::disabledColor, "grey, disabled text"},
        {"header1Color", &G::header1Color, "light blue, dock titles, help h1"},
        {"header2Color", &G::header2Color, "blue, property editor root rows, help h2"},
        {"header3Color", &G::header3Color, "dark blue, property editor headers, help h3"},
        {"scopeSubheaderColor", &G::scopeSubheaderColor, "grey, Develop subpanel captions"},
        {"borderColor", &G::borderColor, "grey, borders"},
        {"tabWidgetBorderColor", &G::tabWidgetBorderColor, "grey, tab widget border"},
        {"unfiledKeywordColor", &G::unfiledKeywordColor, "dull red, unfiled keywords, bookmark not in Library"},
        {"appliedKeywordColor", &G::appliedKeywordColor, "dull yellow, Keywords dock: on this image"},
        {"frameLineColor", &G::frameLineColor, "grey, menu background shade (mb)"},
        {"pushButtonBackgroundColor", &G::pushButtonBackgroundColor, "grey, push buttons"},
        {"scrollBarHandleBackgroundColor", &G::scrollBarHandleBackgroundColor, "grey, scroll bar handle"},
        {"helpColor", &G::helpColor, "dark green, help buttons"},
        {"selectionColor", &G::selectionColor, "slate blue, selection"},
        {"mouseOverColor", &G::mouseOverColor, "dark slate, hover"},
        {"appleBlue", &G::appleBlue, "blue, accent, slider focus, compare chip"},
        {"developColor", &G::developColor, "amber: edits are hidden"},
        {"excludedColor", &G::excludedColor, "red: excluded filter item, invalid query value"},
        {"overLimitColor", &G::overLimitColor, "orange: folder over the subfolder limit"},
        {"selectedOptionColor", &G::selectedOptionColor, "yellow: the selected option in \"A | B\" choices"},
        {"attentionColor", &G::attentionColor, "yellow: \"look here\" (filtering, scope caption)"},
        {"mostSelectedColor", &G::mostSelectedColor, "light grey: the current (most selected) thumb border"},
        {"accentTealColor", &G::accentTealColor, "Develop accent: curve points, region handles"},
        {"glyphColor", &G::glyphColor, "the grey drawn into toolbar glyph pngs"},
        {"resetGlyphColor", &G::resetGlyphColor, "the red drawn into reset.png"},
        {"popupKeyColor", &G::popupKeyColor, "red: key names in popup messages"},
        {"secondaryTextColor", &G::secondaryTextColor, "grey: notes and labels beside the main text"},
        {"darkRed", &G::darkRed, "dark red: an edited value's marker (Created*)"},
        {"findMatchColor", &G::findMatchColor, "dull amber: every find-bar hit in a help page"},
        {"findCurrentColor", &G::findCurrentColor, "bright amber: the current find-bar hit"},
        {"errorColor", &G::errorColor, "red: error text (cssError), input errors"},
        {"warningColor", &G::warningColor, "yellow: warning text (cssWarning), token warning"},
        {"okColor", &G::okColor, "green: ok status (cssOk)"},
        {"iconCachePressureColor", &G::iconCachePressureColor, "orange: status dot, icon cache under test pressure"},
        {"iconCacheJitColor", &G::iconCacheJitColor, "blue: status dot, JIT icon caching"},
        {"alertShowStopperColor", &G::alertShowStopperColor, "Develop alert: show stopper"},
        {"alertWarningColor", &G::alertWarningColor, "Develop alert: warning"},
        {"catalogOwedColor", &G::catalogOwedColor, "catalog editor: the clause that asks for an action"},
        {"folderNotFoundColor", &G::folderNotFoundColor, "Find Duplicates: folder that does not exist"},
        {"appMissingColor", &G::appMissingColor, "External apps: program not found"},
        {"maskOverlayDefaultColor", &G::maskOverlayDefaultColor, "Develop mask overlay until the user picks one"},
        {"pickColor", &G::pickColor, "thumb + loupe badge: picked"},
        {"rejectColor", &G::rejectColor, "thumb + loupe badge: rejected"},
        {"ingestedColor", &G::ingestedColor, "thumb: ingested"},
        {"thumbSelectedColor", &G::thumbSelectedColor, "thumb: selected border"},
        {"thumbUncachedColor", &G::thumbUncachedColor, "thumb: unprocessed, no picture yet"},
        {"thumbPartialPreviewColor", &G::thumbPartialPreviewColor, "thumb: preview, embedded or reduced"},
        {"thumbDevPreviewColor", &G::thumbDevPreviewColor, "thumb: original, full size"},
        {"sidecarColor", &G::sidecarColor, "thumb: has a sidecar"},
        {"offlineColor", &G::offlineColor, "thumb: volume not mounted"},
        {"missingColor", &G::missingColor, "thumb: file gone"},
        {"duplicateColor", &G::duplicateColor, "thumb number badge: duplicate"},
        {"duplicateOkColor", &G::duplicateOkColor, "thumb number badge: okayed"},
        {"viewportLightColor", &G::viewportLightColor, "thumb: zoom viewport rectangle, outer"},
        {"viewportDarkColor", &G::viewportDarkColor, "thumb: zoom viewport rectangle, inner"},
        {"classificationTextColor", &G::classificationTextColor, "loupe rating text"},
        {"classificationOnYellowTextColor", &G::classificationOnYellowTextColor, "loupe rating text on the yellow label"},
        {"libraryColor", &G::libraryColor, "LibTree: Library row"},
        {"collectionColor", &G::collectionColor, "Collections"},
        {"queryColor", &G::queryColor, "Queries"},
        {"targetCollectionColor", &G::targetCollectionColor, "the target collection"},
        {"propertySelectedTextColor", &G::propertySelectedTextColor, "property editor: selected item text"},
        {"auditSuspectColor", &G::auditSuspectColor, "Keyword Audit: suspect"},
        {"auditSuggestedColor", &G::auditSuggestedColor, "Keyword Audit: suggested"},
        {"auditMissingColor", &G::auditMissingColor, "Keyword Audit: missing"},
        {"auditCorrectColor", &G::auditCorrectColor, "Keyword Audit: keywords right"},
        {"auditDecidedColor", &G::auditDecidedColor, "Keyword Audit: replace/remove/add/applied"},
        {"auditNoThumbColor", &G::auditNoThumbColor, "Keyword Audit: no thumbnail"},
        {"progressFocusStackColor", &G::progressFocusStackColor, "status bar progress: Focus Stack"},
        {"progressDemosaicColor", &G::progressDemosaicColor, "status bar progress: Demosaic"},
        {"progressDevPreviewColor", &G::progressDevPreviewColor, "status bar progress: Dev Previews"},
        {"progressPresetAutoColor", &G::progressPresetAutoColor, "status bar progress: Auto Settings"},
        {"progressCatalogColor", &G::progressCatalogColor, "status bar progress: catalog scan"},
        {"progressCatalogLoadColor", &G::progressCatalogLoadColor, "status bar progress: catalog load"},
        {"progressExportColor", &G::progressExportColor, "status bar progress: Export"},
        {"progressDuplicatesColor", &G::progressDuplicatesColor, "progress row: duplicates check"},
        {"progressEditColor", &G::progressEditColor, "progress row: metadata edit writes"},
        {"mapPinColor", &G::mapPinColor, "Map: pin"},
        {"mapPlaceColor", &G::mapPlaceColor, "Map: place outline"},
        {"mapAxisHandleColor", &G::mapAxisHandleColor, "Map: place axis handles"},
        {"mapRotateHandleColor", &G::mapRotateHandleColor, "Map: place rotate handle"},
        {"mapOverlayBgColor", &G::mapOverlayBgColor, "Map: control/banner/preview background"},
        {"mapOverlayTextColor", &G::mapOverlayTextColor, "Map: control/banner/preview text"},
        {"mapOverlayBorderColor", &G::mapOverlayBorderColor, "Map: preview border"},
        {"maskOverlayColor", &G::maskOverlayColor, "Develop mask overlay, as the user picked it"},
        {"labelNoneColor", &G::labelNoneColor, "grey, no label (translucent)"},
        {"labelRedColor", &G::labelRedColor, "dark red, Red label"},
        {"labelYellowColor", &G::labelYellowColor, "dark yellow, Yellow label"},
        {"labelGreenColor", &G::labelGreenColor, "dark green, Green label"},
        {"labelBlueColor", &G::labelBlueColor, "dark blue, Blue label"},
        {"labelPurpleColor", &G::labelPurpleColor, "dark purple, Purple label"},
        {"panelContentBg", &G::panelContentBg, "subpanel content surface"},
        {"groupSeparatorColor", &G::groupSeparatorColor, "rule between control groups inside a panel"},
        {"panelSeparatorColor", &G::panelSeparatorColor, "rule along each panel's bottom edge"},
        {"headerGradientTop", &G::headerGradientTop, "section header band gradient, top"},
        {"headerGradientBottom", &G::headerGradientBottom, "ditto, bottom"},
    };
    const QString bg = G::backgroundColor.name();
    auto hex = [](const QColor &c) {
        if (!c.isValid()) return QString("(not set)");
        return c.alpha() < 255 ? c.name(QColor::HexArgb) : c.name(QColor::HexRgb);
    };
    QString h;
    h += "<html><body style=\"background:" + bg + ";\">";
    h += "<h3>Winnow colors (G::)</h3>";
    h += "<p>Each color as text on the app background, and as a swatch. Values are the "
         "current theme's: colors marked derived in Main/widgetcss.cpp follow the "
         "background shade. " + QString::number(int(std::size(entries))) +
         " colors.</p>";
    h += "<table cellspacing=\"0\" cellpadding=\"4\" border=\"1\" "
         "style=\"border-collapse:collapse; border-color:" + G::borderColor.name() + ";\">";
    h += "<tr><th align=\"left\">Name</th><th align=\"left\">Sample</th>"
         "<th>Swatch</th><th align=\"left\">Value</th><th align=\"left\">RGBA</th>"
         "<th align=\"left\">Used for</th></tr>";
    for (const Entry &e : entries) {
        const QColor &c = *e.color;
        /*  Text is drawn opaque: a translucent color (the label colors) would read
            fainter than it does where it is used, over a thumbnail. */
        const QString solid = c.isValid() ? QColor(c.red(), c.green(), c.blue()).name()
                                          : G::textColor.name();
        h += "<tr>";
        h += "<td><b><font color=\"" + solid + "\">" + QString(e.name) + "</font></b></td>";
        h += "<td><font color=\"" + solid + "\">The quick brown fox 0123</font></td>";
        h += "<td bgcolor=\"" + solid + "\" width=\"60\">&nbsp;</td>";
        h += "<td><tt>" + hex(c) + "</tt></td>";
        h += "<td><tt>" + (c.isValid() ? QString("%1, %2, %3, %4").arg(c.red())
                                             .arg(c.green()).arg(c.blue()).arg(c.alpha())
                                       : QString()) + "</tt></td>";
        h += "<td>" + QString(e.purpose).toHtmlEscaped() + "</td>";
        h += "</tr>";
    }
    h += "</table></body></html>";
    diagnosticsReport(h, "Winnow Diagnostics: Colors");
}

void MW::diagnosticsEmbellish() {diagnosticsReport(embelProperties->diagnostics(), "Winnow Diagnostics: Embellish");}
void MW::diagnosticsFilters() {diagnosticsReport(filters->diagnostics(), "Winnow Diagnostics: Filters");}
void MW::diagnosticsFSTree() {diagnosticsReport(fsTree->diagnostics(), "Winnow Diagnostics: FSTree");}
void MW::diagnosticsBookmarks() {} // dummy for now
void MW::diagnosticsPixmap() {} // dummy for now
void MW::diagnosticsThumb() {} // dummy for now
void MW::toggleIngestProbe()
{
/*
    Arm or disarm the ingest probe (Utilities/ingestprobe.h).

    IT ALSO ARMS THE GUI STALL WATCHDOG, because "the app froze for two seconds" and
    "the loupe was blank" are the same complaint told from either end, and the probe's
    report has a line for stalls that would otherwise always read zero. The watchdog is
    one timer callback four times a second and is never disarmed once started
    (armGuiStallWatchdog is idempotent).

    ARMING CLEARS THE BUFFERS; disarming keeps them, so the report can still be read
    afterwards. That asymmetry is deliberate: a probe is armed to measure what happens
    NEXT, and read after the fact.
*/
    if (G::isLogger) G::log("MW::toggleIngestProbe");
    const bool on = ingestProbeArmAction->isChecked();
    G::isIngestProbe.store(on, std::memory_order_relaxed);
    IngestProbe::Instance().Arm(on);
    /*  The watchdog is armed once and never taken down, so arming the probe LATER has to
        re-tighten its interval -- otherwise it keeps ticking at 250 ms and cannot resolve
        the short pause the probe was armed to find. */
    if (on) armGuiStallWatchdog();
    if (guiStallTimer) guiStallTimer->setInterval(guiStallInterval());
    G::popup->showPopup(on
        ? "Ingest probe recording.<br>Read it at Help > Diagnostics > Ingest probe report."
        : "Ingest probe stopped.  The recording is kept until it is armed again.", 3000);
    updateStatus(true, on ? "Ingest probe recording" : "", "MW::toggleIngestProbe");
}

void MW::diagnosticsIngest()
{
    if (G::isLogger) G::log("MW::diagnosticsIngest");
    diagnosticsReport(IngestProbe::Instance().Report(), "Winnow Diagnostics: Ingest Probe");
}

/* ------------------------------------------------------------------ PANEL PROBE ---- */

void MW::setupPanelProbe()
{
/*
    Register every dock with the panel probe (Utilities/panelprobe.h) and arm it if the
    persisted flag or --panelprobe says so.

    CALLED FROM THE CONSTRUCTOR, not from createActions, because the sequence the probe
    exists to explain -- restoreGeometry, restoreWindowState, placeDocksAddedSince,
    applyDockCollapseState, the workflow workspace -- all runs in MW::showEvent. A probe
    armed any later starts recording after the panels are already the wrong size.

    THE ARMED STATE IS PERSISTED for the same reason.  A menu toggle alone can only ever
    describe the session AFTER the glitch.

    thumbView is watched alongside thumbDock because they are not the same measurement:
    the dock can be the height it was asked for while the view inside it is short by a
    scroll bar, which is exactly the "thumbnails cut in half" report.
*/
    if (G::isLogger) G::log("MW::setupPanelProbe");

    PanelProbe &probe = PanelProbe::Instance();

    struct { QWidget *w; const char *name; } panels[] = {
        {folderDock,        "FolderDock"},
        {favDock,           "BookmarkDock"},
        {filterDock,        "FilterDock"},
        {catalogDock,       "CatalogDock"},
        {keywordsDock,      "KeywordsDock"},
        {collectionsDock,   "CollectionsDock"},
        {queriesDock,       "QueriesDock"},
        {placesDock,        "PlacesDock"},
        {metadataDock,      "MetadataDock"},
        {thumbDock,         "ThumbDock"},
        {embelDock,         "EmbelDock"},
        {developDock,       "DevelopDock"},
        {historyDock,       "HistoryDock"},
        {thumbView,         "thumbView"},
        {centralWidget,     "centralWidget"},
        {this,              "MW"},
    };
    for (const auto &p : panels)
        if (p.w) probe.Watch(p.w, QString::fromLatin1(p.name));

    probe.SetAuditor([this]() { return panelProbeThumbAudit(); });

    /*  --panelprobe (already in the global) OR the persisted tick.  Read directly rather
        than through loadSettings: this is the only consumer, and it has to be true before
        the first showEvent. */
    bool on = G::isPanelProbe.load(std::memory_order_relaxed);
    if (!on && settings) on = settings->value("PanelProbe", false).toBool();
    if (on) {
        G::isPanelProbe.store(true, std::memory_order_relaxed);
        probe.Arm(true);
        probe.Mark("MW constructor (docks created, before first show)");
    }
}

QString MW::panelProbeThumbAudit()
{
/*
    The panel probe's auditor: does the thumbView viewport still hold a whole icon cell?

    A "!" prefix marks a verdict the probe should flag as a suspect (see
    PanelProbe::RunAuditor).  Only a CHANGED verdict is recorded, so this can be called
    on every settled layout without filling the timeline.

    Only meaningful docked top or bottom, where thumbView is a SINGLE row and the dock
    height is the whole budget.  Floating or docked left/right it wraps and scrolls
    vertically, so a part-row is normal rather than a glitch.
*/
    if (!thumbView || !thumbDock || !thumbView->iconViewDelegate) return QString();
    if (thumbDock->isFloating()) return "thumbDock floating -- fit not applicable";
    const Qt::DockWidgetArea area = dockWidgetArea(thumbDock);
    if (area != Qt::BottomDockWidgetArea && area != Qt::TopDockWidgetArea)
        return "thumbDock docked " + QString(area == Qt::LeftDockWidgetArea ? "left" : "right")
               + " (wrapping) -- fit not applicable";

    const int cellH = thumbView->iconViewDelegate->
                      getCellHeightFromThumbHeight(thumbView->iconHeight);
    const int viewportH = thumbView->viewport()->height();
    const int shortBy = cellH - viewportH;

    QString verdict = QString("thumb fit: cell %1  viewport %2  dock %3  "
                              "thumbView minmax %4..%5")
                          .arg(cellH).arg(viewportH).arg(thumbDock->height())
                          .arg(thumbView->minimumHeight()).arg(thumbView->maximumHeight());
    /*  Two pixels of rounding nobody can see is not the complaint; a cell cut through
        the middle is. */
    if (shortBy > 2)
        return "!CLIPPED: thumb cell " + QString::number(cellH) + " is " +
               QString::number(shortBy) + " px taller than the viewport (" +
               QString::number(viewportH) + ").  " + verdict +
               panelProbeStripBlockers();
    return verdict;
}

QString MW::panelProbeStripBlockers()
{
/*
    WHO IS HOLDING THE FILMSTRIP SHORT. A top or bottom strip's height is whatever the
    window has left over the side areas and the central widget, and a side area can be no
    shorter than its TALLEST minimum, counting docks tabbed behind the one on show. So
    when a resizeDocks for the strip is refused, the cause is a panel sitting at its own
    minimum height. Name each one, so the report says what to look at (2026-12-20: the
    Keywords dock's grip heights made its minimum 1272 px and held the strip to 184).

    A closed dock is skipped: its toggle action is unchecked. A tabbed dock that is not
    the current tab is still open, and still counts.
*/
    QStringList at;
    for (QDockWidget *d : findChildren<QDockWidget *>()) {
        if (d == thumbDock || d->isFloating()) continue;
        if (!d->toggleViewAction()->isChecked()) continue;
        const Qt::DockWidgetArea a = dockWidgetArea(d);
        if (a != Qt::LeftDockWidgetArea && a != Qt::RightDockWidgetArea) continue;
        const int minH = qMax(d->minimumHeight(), d->minimumSizeHint().height());
        if (d->height() > minH + 2) continue;
        at << QString("%1 (%2, min %3)").arg(d->objectName(),
                                            a == Qt::LeftDockWidgetArea ? "left" : "right")
                                         .arg(minH);
    }
    if (QWidget *c = QMainWindow::centralWidget()) {
        const int minH = qMax(c->minimumHeight(), c->minimumSizeHint().height());
        if (c->height() <= minH + 2)
            at << QString("centralWidget (min %1)").arg(minH);
    }
    if (at.isEmpty()) return "  No side panel is at its minimum height.";
    return "  At minimum height, holding the strip: " + at.join(", ") + ".";
}

void MW::togglePanelProbe()
{
/*
    Arm or disarm the panel probe (Utilities/panelprobe.h).

    THE TICK IS PERSISTED, unlike the ingest probe's.  The panel glitches are startup and
    layout-restore glitches, so the useful session is the NEXT one; a toggle that only
    applied to the current session could never record the thing it was ticked for.

    ARMING CLEARS THE BUFFERS; disarming keeps them so the report can still be read.
*/
    if (G::isLogger) G::log("MW::togglePanelProbe");
    const bool on = panelProbeArmAction->isChecked();
    G::isPanelProbe.store(on, std::memory_order_relaxed);
    PanelProbe::Instance().Arm(on);
    if (settings) settings->setValue("PanelProbe", on);
    if (on) PanelProbe::Instance().Mark("armed from Help > Diagnostics");
    G::popup->showPopup(on
        ? "Panel probe recording, and armed for the next launch.<br>"
          "Read it at Help > Diagnostics > Panel probe report."
        : "Panel probe stopped.  The recording is kept until it is armed again.", 4000);
    updateStatus(true, on ? "Panel probe recording" : "", "MW::togglePanelProbe");
}

void MW::diagnosticsPanel()
{
    if (G::isLogger) G::log("MW::diagnosticsPanel");
    diagnosticsReport(PanelProbe::Instance().Report(), "Winnow Diagnostics: Panel Probe");
}
void MW::diagnosticsZoom() {} // dummy for now

QString MW::keywordDiagnostics()
{
/*
    EVERYTHING THE KEYWORD SYSTEM KNOWS, FROM ITS FOUR STORES AT ONCE, and the point of
    the report is that there ARE four and they are supposed to agree:

      the FILES      dc:subject and lr:hierarchicalSubject, as written
      the DATAMODEL  G::KeywordsColumn / KeywordPathsColumn / KeywordsAllColumn, which is
                     what the Filters panel counts
      the CATALOG    `keyword` + `image_keyword`, the OBSERVED vocabulary, which is what
                     the Keywords dock and every cross-folder search count
      the VOCAB      the `vocab` tree the user curates, which is what decides whether a
                     keyword reads as filed or unfiled

    EVERY KEYWORD BUG SO FAR HAS BEEN A DISAGREEMENT BETWEEN TWO OF THEM, and each was
    found late and by accident -- a keyword reading 574 images in one panel and 1 in the
    other (schema 12), links that had drifted from the text they are derived from (schema
    11 and 12 both), a rename that never persisted because synonyms bound as null. None of
    them announced itself. So the report leads with the comparisons rather than with the
    inventory: the drift audit, the two counts of the same keyword side by side, and what
    the current image carries at each of the four levels.

    READ-ONLY AND ON DEMAND. It queries the catalog and walks the vocabulary on the GUI
    thread, which is why it is a menu item and not something a load path calls. The drift
    audit is sampled (see Catalog::keywordAudit) so the cost stays bounded on a library.
*/
    if (G::isLogger) G::log("MW::keywordDiagnostics");

    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);

    rpt << Utilities::centeredRptHdr('=', "Keyword Diagnostics");
    rpt << "\n";

    Catalog &cat = Catalog::instance();
    const bool haveCat = cat.isAvailable();

    /* ---------------------------------------------------------------------------
       Context
       --------------------------------------------------------------------------- */
    rpt << "\n" << "Context";
    rpt << "\n" << "  Database                = " << CacheDb::instance().path();
    rpt << "\n" << "  Catalog available       = " << G::s(haveCat);
    rpt << "\n" << "  Scope                   = "
        << (G::scope == G::Scope::Catalog ? "Catalog" : "Folders");
    rpt << "\n" << "  Current folder          = "
        << (dm ? dm->primaryFolderPath() : QString());
    rpt << "\n" << "  Datamodel rows          = " << G::s(dm ? dm->rowCount() : 0);
    rpt << "\n" << "  Keywords dock           = "
        << (keywordsDock ? (keywordsDock->isVisible() ? "visible" : "hidden")
                         : "not constructed");
    rpt << "\n" << "  Dock refresh pending    = " << G::s(keywordsDockRefreshPending);
    rpt << "\n";

    /* ---------------------------------------------------------------------------
       The catalog tables, and the drift audit that is the reason for this report
       --------------------------------------------------------------------------- */
    const KeywordAudit a = cat.keywordAudit();

    rpt << "\n" << "Catalog keyword tables (the OBSERVED vocabulary)";
    if (!a.available) {
        rpt << "\n" << "  (database not open -- nothing to report)";
    }
    else {
        rpt << "\n" << "  Schema version          = " << G::s(a.schemaVersion)
            << "   (code expects " << G::s(CacheDb::schemaVersion()) << ")";
        rpt << "\n" << "  Live images             = " << G::s(a.liveImages);
        rpt << "\n" << "  ... carrying keyword text = " << G::s(a.imagesWithText);
        rpt << "\n" << "  ... carrying links        = " << G::s(a.imagesWithLinks);
        rpt << "\n" << "  keyword rows            = " << G::s(a.keywordRows);
        /*  The AUTHORED vocabulary is not a catalog table any more: it lives in
            userdata.db (Datamodel/userdb.h). Counted here so the two sit side by side. */
        int vocabRows = -1;
        {
            QSqlQuery vq(UserDb::instance().db());
            if (vq.exec("SELECT COUNT(*) FROM vocab") && vq.next())
                vocabRows = vq.value(0).toInt();
        }
        rpt << "\n" << "  vocab rows (userdata.db) = " << G::s(vocabRows);
        rpt << "\n" << "  image_keyword links     = " << G::s(a.links);
        rpt << "\n" << "  Keywords nothing links to = " << G::s(a.unlinkedKeywords)
            << "   (prunable)";
        rpt << "\n" << "  Links to a missing keyword = " << G::s(a.orphanLinksNoKeyword);
        rpt << "\n" << "  Links to a missing image   = " << G::s(a.orphanLinksNoImage);
        rpt << "\n" << "  Images with links and no text = " << G::s(a.linksWithoutText)
            << "   (not rebuildable from the file)";
    }
    rpt << "\n";

    rpt << "\n" << "Link drift: do an image's links match the text they are derived from?";
    if (!a.available) {
        rpt << "\n" << "  (not checked)";
    }
    else if (a.sampled == 0) {
        rpt << "\n" << "  No image carries keyword text -- nothing to compare.";
    }
    else {
        rpt << "\n" << "  Images sampled          = " << G::s(a.sampled)
            << " of " << G::s(a.imagesWithText);
        rpt << "\n" << "  Images that disagree    = " << G::s(a.drifted);
        rpt << "\n" << "  Links missing           = " << G::s(a.missingLinks);
        rpt << "\n" << "  Links the text does not carry = " << G::s(a.extraLinks);
        if (a.drifted == 0) {
            rpt << "\n" << "  CLEAN -- every sampled image's links are the prefix";
            rpt << "\n" << "  expansion of its own keywords_literal + keywordpaths.";
        }
        else {
            rpt << "\n";
            rpt << "\n" << "  THIS IS THE FAULT SCHEMA 11 AND 12 REPAIRED. A rescan cannot fix it:";
            rpt << "\n" << "  the text and the freshness stamps are correct, so commit() skips";
            rpt << "\n" << "  the row. Examples:";
            for (const QString &e : a.examples) rpt << "\n" << "    " << e;
        }
    }
    rpt << "\n";

    /* ---------------------------------------------------------------------------
       The authored vocabulary, walked
       --------------------------------------------------------------------------- */
    rpt << "\n" << "Authored vocabulary (the `vocab` tree, what the user curates)";
    if (!keywordVocab) {
        rpt << "\n" << "  (not constructed)";
    }
    else if (keywordVocab->rowCount(QModelIndex()) == 0) {
        rpt << "\n" << "  NOT LOADED (or empty). It loads lazily -- opening the Keywords";
        rpt << "\n" << "  panel or a filter build fills it.";
    }
    else {
        int nodes = 0, roots = 0, leaves = 0, deepest = 0;
        int withSynonyms = 0, notExportable = 0, zeroCount = 0;
        /*  Folded leaf -> the paths using it, so a name living under two parents can be
            named rather than only counted. That ambiguity is the whole reason keyword
            identity is the path, and 59 of one library's 3,975 names had it. */
        QMap<QString, QStringList> leafUse;
        QSet<QString> vocabFold;

        std::function<void(const QModelIndex &, int)> walk =
            [&](const QModelIndex &parent, int depth) {
            const int n = keywordVocab->rowCount(parent);
            for (int i = 0; i < n; ++i) {
                const QModelIndex idx = keywordVocab->index(i, 0, parent);
                const QString path = idx.data(KeywordVocab::PathRole).toString();
                nodes++;
                if (depth == 1) roots++;
                if (depth > deepest) deepest = depth;
                if (keywordVocab->rowCount(idx) == 0) leaves++;
                if (!idx.data(KeywordVocab::SynonymsRole).toStringList().isEmpty())
                    withSynonyms++;
                if (!idx.data(KeywordVocab::ExportableRole).toBool()) notExportable++;
                if (idx.data(KeywordVocab::CountRole).toInt() == 0) zeroCount++;
                if (!path.isEmpty()) {
                    vocabFold.insert(keywordFold(path));
                    leafUse[keywordFold(keywordLeafOf(path))] << path;
                }
                walk(idx, depth + 1);
            }
        };
        walk(QModelIndex(), 1);

        rpt << "\n" << "  Nodes                   = " << G::s(nodes);
        rpt << "\n" << "  Roots                   = " << G::s(roots);
        rpt << "\n" << "  Leaves                  = " << G::s(leaves);
        rpt << "\n" << "  Deepest branch          = " << G::s(deepest);
        rpt << "\n" << "  With synonyms           = " << G::s(withSynonyms);
        rpt << "\n" << "  Not exportable          = " << G::s(notExportable);
        rpt << "\n" << "  No images (empty branch) = " << G::s(zeroCount)
            << "   (legitimate here, impossible in `keyword`)";

        int ambiguous = 0;
        QStringList ambiguousLines;
        for (auto it = leafUse.constBegin(); it != leafUse.constEnd(); ++it) {
            if (it.value().size() < 2) continue;
            ambiguous++;
            if (ambiguousLines.size() < 10)
                ambiguousLines << QString("    %1").arg(it.value().join("   |   "));
        }
        rpt << "\n" << "  Names under >1 parent   = " << G::s(ambiguous)
            << "   (why identity is the PATH)";
        for (const QString &l : ambiguousLines) rpt << "\n" << l;

        /*  THE TWO VOCABULARIES COMPARED. An observed path with no authored node is an
            UNFILED keyword -- the thing the Filters panel draws in italic and the
            Keywords dock offers to merge. An authored node the catalog has never seen is
            the opposite and is not a fault: an empty branch made room for. */
        if (haveCat) {
            const QList<CatalogKeyword> observed = cat.keywords();
            QList<CatalogKeyword> unfiled;
            QSet<QString> observedFold;
            for (const CatalogKeyword &k : observed) {
                observedFold.insert(keywordFold(k.path));
                if (!vocabFold.contains(keywordFold(k.path))) unfiled << k;
            }
            int authoredOnly = 0;
            for (const QString &f : vocabFold)
                if (!observedFold.contains(f)) authoredOnly++;

            std::sort(unfiled.begin(), unfiled.end(),
                      [](const CatalogKeyword &x, const CatalogKeyword &y) {
                          return x.count > y.count;
                      });

            rpt << "\n";
            rpt << "\n" << "  Observed paths            = " << G::s(observed.size());
            rpt << "\n" << "  ... unfiled (no vocab node) = " << G::s(unfiled.size());
            rpt << "\n" << "  Authored nodes never observed = " << G::s(authoredOnly)
                << "   (empty branches -- not a fault)";
            rpt << "\n" << "  Filters panel unfiled count (top-most) = "
                << G::s(filters ? filters->unfiledKeywordCount() : -1);
            if (!unfiled.isEmpty()) {
                rpt << "\n" << "  Biggest unfiled keywords:";
                for (int i = 0; i < unfiled.size() && i < 15; ++i)
                    rpt << "\n" << QString("    %1  %2")
                               .arg(unfiled.at(i).count, 7).arg(unfiled.at(i).path);
            }
        }
    }
    rpt << "\n";

    /* ---------------------------------------------------------------------------
       Flat keywords -- what the tidy operation would see
       --------------------------------------------------------------------------- */
    rpt << "\n" << "Flat keywords (carried as a ROOT after leaf consumption)";
    if (!haveCat) {
        rpt << "\n" << "  (no catalog)";
    }
    else {
        const QList<CatalogKeyword> flat = cat.flatKeywords();
        rpt << "\n" << "  Distinct flat keywords  = " << G::s(flat.size());
        rpt << "\n" << "  (Tidy keywords... files these into the tree)";
        for (int i = 0; i < flat.size() && i < 15; ++i)
            rpt << "\n" << QString("    %1  %2")
                       .arg(flat.at(i).count, 7).arg(flat.at(i).path);
        if (flat.size() > 15)
            rpt << "\n" << QString("    ... and %1 more").arg(flat.size() - 15);
    }
    rpt << "\n";

    /* ---------------------------------------------------------------------------
       The two counts of one keyword, side by side -- the disagreement that started it
       --------------------------------------------------------------------------- */
    rpt << "\n" << "Counts compared: Filters (datamodel) vs catalog (links)";
    if (!haveCat || !filters) {
        rpt << "\n" << "  (needs the catalog and the Filters panel)";
    }
    else if (G::scope != G::Scope::Catalog) {
        rpt << "\n" << "  Folders scope: the two SHOULD differ -- the catalog counts the";
        rpt << "\n" << "  whole library and the datamodel holds one folder. Not compared.";
    }
    else {
        const QList<CatalogKeyword> observed = cat.keywords();
        int compared = 0, disagree = 0;
        QStringList lines;
        for (const CatalogKeyword &k : observed) {
            const int inFilters = filters->keywordItemCount(k.path, /*filtered*/ false);
            if (inFilters < 0) continue;        // no item: nothing was claimed
            compared++;
            if (inFilters == k.count) continue;
            disagree++;
            if (lines.size() < 20)
                lines << QString("    %1  filters %2   catalog %3")
                             .arg(k.path, -60).arg(inFilters, 7).arg(k.count, 7);
        }
        rpt << "\n" << "  Keywords compared       = " << G::s(compared);
        rpt << "\n" << "  Keywords that disagree  = " << G::s(disagree);
        for (const QString &l : lines) rpt << "\n" << l;
        if (disagree > lines.size())
            rpt << "\n" << QString("    ... and %1 more").arg(disagree - lines.size());
    }
    rpt << "\n";

    /* ---------------------------------------------------------------------------
       The current image at all four levels
       --------------------------------------------------------------------------- */
    rpt << "\n" << "Current image";
    const int dmRow = (dm && dm->currentSfRow >= 0)
                          ? dm->modelRowFromProxyRow(dm->currentSfRow) : -1;
    if (dmRow < 0) {
        rpt << "\n" << "  (no current image)";
    }
    else {
        const QString fPath = dm->currentKey;
        const QStringList literal =
            dm->index(dmRow, G::KeywordsColumn).data().toStringList();
        const QStringList paths =
            dm->index(dmRow, G::KeywordPathsColumn).data().toStringList();
        const QStringList all =
            dm->index(dmRow, G::KeywordsAllColumn).data().toStringList();
        const QStringList effective = keywordEffectivePaths(literal, paths);
        const QStringList expanded = keywordPrefixExpand(effective);

        rpt << "\n" << "  Path                    = " << fPath;
        rpt << "\n" << "  dc:subject (literal)    = " << literal.join(", ");
        rpt << "\n" << "  lr:hierarchicalSubject  = " << paths.join(", ");
        rpt << "\n" << "  Effective paths         = " << effective.join(", ");
        rpt << "\n" << "  Prefix expansion        = " << expanded.join(", ");
        rpt << "\n" << "  KeywordsAllColumn       = " << all.join(", ");
        /*  The expansion is what the commit derives the links from, so a column
            that differs from it is the datamodel-side half of the same drift the
            audit above measures in the database. */
        rpt << "\n" << "  Column matches expansion = "
            << G::s(QSet<QString>(all.constBegin(), all.constEnd())
                    == QSet<QString>(expanded.constBegin(), expanded.constEnd()));
        if (keywordVocab) {
            QStringList unfiledHere;
            for (const QString &p : effective)
                if (!keywordVocab->indexForPath(p).isValid()) unfiledHere << p;
            rpt << "\n" << "  Not in the vocabulary   = "
                << (unfiledHere.isEmpty() ? "(none)" : unfiledHere.join(", "));
        }
    }
    rpt << "\n";

    /* ---------------------------------------------------------------------------
       The selection -- what the dock's tag zone is showing
       --------------------------------------------------------------------------- */
    const QMap<QString, int> inSel = keywordsInSelection();
    const int selCount = dm ? RowSelection::Count(dm->selectionModel) : 0;
    rpt << "\n" << "Selection (" << G::s(selCount) << " images, "
        << G::s(inSel.size()) << " distinct keywords)";
    if (inSel.isEmpty()) {
        rpt << "\n" << "  (no keywords on the selection)";
    }
    else {
        for (auto it = inSel.constBegin(); it != inSel.constEnd(); ++it)
            rpt << "\n" << QString("    %1  %2%3")
                       .arg(it.value(), 7).arg(it.key())
                       .arg(it.value() < selCount ? "   (on some)" : "");
    }
    rpt << "\n";

    /* ---------------------------------------------------------------------------
       The keyword list itself, indented -- last, because it is the long one
       --------------------------------------------------------------------------- */
    rpt << "\n" << "Keyword list (indented, as the Keywords dock draws it)";
    rpt << "\n" << "  Columns: node, images carrying it (subtree total -- every image is";
    rpt << "\n" << "  linked to every ancestor), then markers:";
    rpt << "\n" << "    ~  has synonyms      x  not exportable      ?  not in the catalog";
    if (keywordVocab && keywordVocab->rowCount(QModelIndex()) > 0) {
        /*  THE MODEL IS WALKED, NOT THE CATALOG, so the order and the shape are the
            dock's own -- a report that re-derived the tree from paths could differ from
            the panel the user is looking at, which is the one thing it must not do. */
        std::function<void(const QModelIndex &, int)> draw =
            [&](const QModelIndex &parent, int depth) {
            const int n = keywordVocab->rowCount(parent);
            for (int i = 0; i < n; ++i) {
                const QModelIndex idx = keywordVocab->index(i, 0, parent);
                const QString name = idx.data(Qt::DisplayRole).toString();
                const int count = idx.data(KeywordVocab::CountRole).toInt();
                QString marks;
                if (!idx.data(KeywordVocab::SynonymsRole).toStringList().isEmpty())
                    marks += " ~";
                if (!idx.data(KeywordVocab::ExportableRole).toBool()) marks += " x";
                if (count == 0) marks += " ?";
                const QString indented = QString(4 + depth * 2, ' ') + name;
                rpt << "\n" << indented.leftJustified(70, ' ')
                    << QString("%1").arg(count, 7) << marks;
                draw(idx, depth + 1);
            }
        };
        draw(QModelIndex(), 0);
    }
    else if (haveCat) {
        /*  NO AUTHORED VOCABULARY TO DRAW, so the OBSERVED one stands in -- which is the
            state a user who has never opened the Keywords dock is actually in, and the
            one where "show me the keyword list" is least likely to be answered by
            anything else on screen. Catalog::keywords() comes back ordered by pathfold,
            and that IS depth-first order for a tree: a parent's path is its children's
            prefix, so it sorts immediately before them and the indent needs no sort of
            its own. */
        rpt << "\n" << "  (the authored vocabulary is not loaded -- showing the OBSERVED";
        rpt << "\n" << "  keywords from the catalog instead)";
        for (const CatalogKeyword &k : cat.keywords()) {
            const int depth = keywordNodes(k.path).size() - 1;
            const QString indented = QString(4 + depth * 2, ' ') + k.name;
            rpt << "\n" << indented.leftJustified(70, ' ')
                << QString("%1").arg(k.count, 7);
        }
    }
    else {
        rpt << "\n" << "  (no vocabulary loaded and no catalog -- nothing to list)";
    }
    rpt << "\n";

    return reportString;
}

void MW::diagnosticsKeywords()
{
/*
    THE BUSY CURSOR IS NOT DECORATION. The report runs a drift audit over as many as
    20,000 images and two whole-vocabulary queries, which on a library is seconds of a
    window that is otherwise doing nothing visible.
*/
    if (G::isLogger) G::log("MW::diagnosticsKeywords");
    QGuiApplication::setOverrideCursor(WaitCursor::Get(Qt::BusyCursor));
    const QString rpt = this->keywordDiagnostics();
    QGuiApplication::restoreOverrideCursor();
    diagnosticsReport(rpt, "Winnow Diagnostics: Keywords");
}

namespace {

/* Long lists are capped: the report is for finding the pattern, and 43,000 lines of one
   reason say no more than 500 do. The count of the rest is always given. */
constexpr int kCatalogDiagListCap = 500;

QString catalogDiagList(const QString &heading, const QVector<CatalogGapItem> &items)
{
    QString out;
    QTextStream rpt(&out);
    rpt << "\n" << heading << " (" << items.size() << ")\n";
    rpt << QString(heading.size(), '-') << "\n";
    if (items.isEmpty()) { rpt << "  none\n"; return out; }

    /* Grouped by reason, so a list of 13 files with two different causes reads as two
       causes, not thirteen lines to sort by eye. */
    QMap<QString, QStringList> byReason;
    for (const CatalogGapItem &i : items) byReason[i.reason] << i.path;
    int shown = 0;
    for (auto it = byReason.constBegin(); it != byReason.constEnd(); ++it) {
        rpt << "  " << it.key() << " (" << it.value().size() << "):\n";
        QStringList paths = it.value();
        paths.sort();
        for (const QString &p : std::as_const(paths)) {
            if (shown >= kCatalogDiagListCap) break;
            rpt << "    " << p << "\n";
            ++shown;
        }
    }
    if (items.size() > shown)
        rpt << "  ... and " << items.size() - shown << " more\n";
    return out;
}

QString catalogDiagMs(qint64 ms, int files)
{
    QString s = QString("%1 s").arg(ms / 1000.0, 0, 'f', 1);
    if (files > 0)
        s += QString("  (%1 ms/file, %2 files/s)")
                 .arg(double(ms) / files, 0, 'f', 2)
                 .arg(ms > 0 ? files * 1000.0 / ms : 0.0, 0, 'f', 1);
    return s;
}

/*  THE WHOLE REPORT, built OFF THE GUI THREAD: it walks every folder in scope and stats
    every file, which on a 100k library is seconds to minutes. Nothing here touches MW;
    everything it needs is passed in by value. */
QString buildCatalogDiagnostics(const CatalogScope &scope, const QSet<QString> &exts,
                                const CatalogScanStats &st, bool scanning,
                                bool incomplete, int uncatalogable)
{
    QElapsedTimer t;
    t.start();
    const QVector<CatalogDiskFile> disk = catalogScopeFiles(scope, exts, true);
    const qint64 walkMs = t.elapsed();
    t.start();
    const QVector<CatalogPathInfo> rows = Catalog::instance().allPaths();
    const qint64 readMs = t.elapsed();

    const MountSnapshot mounts = MountSnapshot::take();
    const CatalogGapReport g = catalogAnalyzeGap(
        disk, rows, scope,
        [](const QString &p) { return cachePathKey(p); },
        [](const QString &p) { return QFileInfo::exists(p); },
        [&mounts](const QString &p) { return mounts.isPathMounted(p); });

    int live = 0;
    for (const CatalogPathInfo &r : rows) if (r.live) ++live;
    const QLocale loc;

    QString out;
    QTextStream rpt(&out);
    rpt << "Catalog Diagnostics  " << QDateTime::currentDateTime().toString(Qt::ISODate)
        << "\n\n";
    rpt << "WHAT THIS IS. The Manage Catalog status line compares the images the\n"
           "scope's folders hold on disk with the rows the catalog holds. This report\n"
           "names every file behind any difference, with the reason it is there.\n\n";

    rpt << "Summary\n-------\n";
    rpt << "  On disk in scope:          " << loc.toString(g.onDisk) << "\n";
    rpt << "  Catalog rows:              " << loc.toString(g.rows)
        << "  (live " << loc.toString(live) << ", demoted "
        << loc.toString(g.rows - live) << ", unreadable stubs "
        << loc.toString(g.unreadable.size()) << ")\n";
    rpt << "  Difference (disk - rows):  " << loc.toString(g.onDisk - g.rows) << "\n";
    rpt << "    = on disk, not catalogued  " << loc.toString(g.notCatalogued.size())
        << "  (zero-byte " << g.zeroByte << ", name twins " << g.collisions
        << ", not in index " << g.neverIndexed << ")\n";
    rpt << "    - catalogued, not on disk  " << loc.toString(g.notOnDisk.size()) << "\n";
    rpt << "    - catalogued outside scope " << loc.toString(g.outsideScope.size())
        << "\n";
    rpt << "  Changed since indexed:     " << loc.toString(g.stale.size())
        << "  (a Scan refreshes these)\n";
    rpt << "  Uncatalogable, last scan:  " << loc.toString(uncatalogable) << "\n";
    rpt << "  Scan state:                "
        << (scanning ? "running" : incomplete ? "last scan did not finish (resumes at "
                                                "next launch)"
                                              : "idle")
        << "\n";
    rpt << "  This report:               walk + stat " << catalogDiagMs(walkMs, g.onDisk)
        << ", read index " << catalogDiagMs(readMs, 0) << "\n";

    rpt << "\nScope table\n-----------\n";
    for (const CatalogScopeEntry &e : scope) {
        const bool exists = QFileInfo::exists(e.path);
        rpt << "  " << (e.include ? "Include " : "Exclude ")
            << (e.recurse ? "+subfolders " : "folder only ") << e.path
            << (exists ? "" : !mounts.isPathMounted(e.path) ? "  [volume not mounted]"
                                                              : "  [missing]")
            << "\n";
    }
    if (scope.isEmpty()) rpt << "  (empty -- nothing is catalogued)\n";

    rpt << catalogDiagList("On disk, not catalogued", g.notCatalogued);
    rpt << catalogDiagList("Catalogued, not found on disk", g.notOnDisk);
    rpt << catalogDiagList("Catalogued outside the scope", g.outsideScope);
    rpt << catalogDiagList("Changed since indexed", g.stale);
    rpt << catalogDiagList("Unreadable (stub rows)", g.unreadable);

    rpt << "\nLast scan\n---------\n";
    if (!st.ran) {
        rpt << "  No scan has run this session.\n";
    }
    else {
        const QDateTime end = st.ended.isValid() ? st.ended
                                                 : QDateTime::currentDateTime();
        const qint64 wallMs = st.started.msecsTo(end);
        rpt << "  Started:      " << st.started.toString(Qt::ISODate) << "\n";
        rpt << "  Ended:        "
            << (st.ended.isValid() ? st.ended.toString(Qt::ISODate)
                                   : QString("(running)"))
            << (st.aborted ? "  (stopped early)" : "") << "\n";
        rpt << "  Wall time:    " << catalogDiagMs(wallMs, 0) << "\n";
        rpt << "  Folders:      " << loc.toString(st.folders) << "\n";
        rpt << "  Files:        stat'd " << loc.toString(st.scanned) << ", stale "
            << loc.toString(st.stale) << ", parsed " << loc.toString(st.parsed)
            << ", indexed " << loc.toString(st.indexed) << ", unreadable "
            << loc.toString(st.unreadable) << "\n";
        rpt << "  Skipped:      zero-byte " << st.zeroByte << ", name twins "
            << st.collisions << "\n";
        rpt << "  Changes:      new folders " << st.newFolders << ", demoted "
            << st.demoted << "\n";
        rpt << "\n  Where the time went (active time; pauses listed separately)\n";
        rpt << "    walk scope   " << catalogDiagMs(st.walkMs, 0) << "\n";
        rpt << "    list dirs    " << catalogDiagMs(st.listMs, 0) << "\n";
        rpt << "    reconcile    " << catalogDiagMs(st.reconcileMs, 0) << "\n";
        rpt << "    stat/stamp   " << catalogDiagMs(st.stampMs, st.scanned) << "\n";
        rpt << "    staleOf      " << catalogDiagMs(st.staleMs, st.scanned) << "\n";
        rpt << "    parse        " << catalogDiagMs(st.parseMs, st.parsed) << "\n";
        rpt << "    commit       " << catalogDiagMs(st.commitMs, st.parsed) << "\n";
        rpt << "    paused       " << catalogDiagMs(st.pausedMs, 0)
            << "  (giving way to folder loads)\n";
    }
    return out;
}

}  // namespace

void MW::diagnosticsCatalog()
{
/*
    OFF THE GUI THREAD, with the popup up first: the report walks and stats the whole
    scope, which on a large library is well over the one second anything may take without
    saying so. One at a time -- a second request while one is running is dropped.
*/
    if (G::isLogger) G::log("MW::diagnosticsCatalog");
    static bool busy = false;
    if (busy) return;

    const QString title = "Winnow Diagnostics: Catalog";
    if (!Catalog::instance().isAvailable()) {
        diagnosticsReport("The catalog is unavailable -- the local index database could "
                          "not be opened.", title);
        return;
    }

    QSet<QString> exts;
    if (metadata) for (const QString &e : metadata->supportedFormats) exts << e;
    const CatalogScope scope = catalogScope;
    const CatalogScanStats st = catalogScanner ? catalogScanner->lastStats()
                                               : CatalogScanStats();
    const bool scanning = catalogScanner && catalogScanner->isRunning();
    const bool incomplete = catalogScanIncomplete && !scanning;
    const int uncatalogable = catalogUncatalogable;

    busy = true;
    if (G::popup) G::popup->showPopupNow("Checking the catalog against the disk...",
                                         600000);
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, title]() {
        const QString rpt = watcher->result();
        watcher->deleteLater();
        busy = false;
        diagnosticsReport(rpt, title);
        if (G::popup) G::popup->reset();
    });
    watcher->setFuture(QtConcurrent::run([scope, exts, st, scanning, incomplete,
                                          uncatalogable]() {
        return buildCatalogDiagnostics(scope, exts, st, scanning, incomplete,
                                       uncatalogable);
    }));
}

void MW::diagnosticsReport(QString reportString, QString title)
{
    ReportDialog *dlg = new ReportDialog(this);
    dlg->setReport(title, reportString);

    // fitDiagnostics still works because we provided a browser() getter
    fitDiagnostics(dlg, dlg->browser());

    openWindows.append(dlg);
    dlg->show();
    dlg->setFocus();
}

void MW::allIssuesReport()
{
/*
    Show the issue log, which is stored in the file G::issueLogFile
*/
    if (G::issueLog == nullptr) return;
    diagnosticsReport(G::issueLog->logText(), "Winnow Issues");
}

void MW::sessionIssuesReport()
{
/*
    Show the issues from the current session (from when Winnow was opened).
    Appends a "repeated" summary from issueDedup so collapsed floods still surface.
*/
    if (G::isLogger) G::log("MW::SessionIssuesReport");
    QString body = G::issueList.join("\n");
    QStringList dedup = G::issueDedupReport();
    if (!dedup.isEmpty()) {
        body += "\n\n----- Repeated (collapsed) issues -----\n";
        body += dedup.join("\n");
    }
    diagnosticsReport(body, "Winnow Session Issues");
}

void MW::logReport()
{
/*
    Show the issues from the current session (from when Winnow was opened)
*/
    if (G::isLogger) G::log("MW::logReport");

    QString content;
    QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/Log/WinnowLog.txt";
    QFile logFile(path);

    qDebug() << "MW::logReport  file.exists =" << logFile.exists() << logFile.isOpen();
    if (logFile.isOpen()) logFile.close();

    if (logFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&logFile);
        content = in.readAll();
        logFile.close();
        if (content.length())
            diagnosticsReport(content, "Winnow Log");
        else
            G::popup->showPopup("The log is empty.", 2000);
    } else {
        G::popup->showPopup("Failed to open log.", 2000);
    }

}

/* ---------------------------------------------------------------------------
   ISSUE REPORT

   Help > Report issues or feedback sends ONE file, WinnowReport.txt, built from the
   logs rather than the logs themselves. The raw logs were 25 MB (WinnowLog.txt) and 10 MB
   (WinnowIssueLog.txt): mail servers refused them, and what mattered was a few dozen
   lines among tens of thousands of repeats. The report holds:

       1. Winnow version, Qt, CPU and OS (issueSystemInfo).
       2. Issues from the last reportSessions sessions, each distinct issue once with
          its repeat count.
       3. The last reportActivityLines lines of WinnowLog.txt.
       4. Winnow crash and hang records from the last reportCrashDays days, the newest
          in full: Winnow's own (Utilities/crashhandler.h), macOS DiagnosticReports,
          Windows Error Reporting (see reportCrash).

   Issue::redactReport (Log/issue.cpp, REPORT PRIVACY) shows the home folder as "~" and
   hides crash-report device IDs; hideFolders also replaces the folders in every path
   with "…", keeping file names (the file type is usually what matters).
   --------------------------------------------------------------------------- */

static QString reportIssues(const QString &logDir, int sessions, int maxLines)
{
    QFile f(logDir + "/WinnowIssueLog.txt");
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return "(No issue log.)\n";
    const QStringList lines = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);

    // Start at the sessions-th last "New Session" marker (or the top of the file).
    qsizetype start = 0;
    int found = 0;
    for (qsizetype i = lines.size() - 1; i >= 0; --i) {
        if (lines.at(i).contains("----- New Session -----") && ++found == sessions) {
            start = i;
            break;
        }
    }

    /* Collapse repeats within each session on Issue::collapseKey (type, source and
       message; the row and path differ from one repeat to the next). The count goes in
       a fixed column in front of the line, "  12x", so the counts line up and the
       issue lines keep their own columns. A session marker gets no count column. */
    const int countWidth = 7;
    const QString noCount(countWidth, ' ');
    QStringList out;
    QHash<QString, qsizetype> firstAt;      // key -> index in out
    QHash<QString, int> counts;
    auto flushCounts = [&] {
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
            QString &line = out[firstAt.value(it.key())];
            if (it.value() > 1)
                line.replace(0, countWidth,
                             (QString::number(it.value()) + "x").rightJustified(countWidth - 2)
                                 + "  ");
        }
        counts.clear();
        firstAt.clear();
    };
    for (qsizetype i = start; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        if (line.contains("----- New Session -----")) {
            flushCounts();
            out << "" << line;
            continue;
        }
        const QString key = Issue::collapseKey(line);
        if (counts.contains(key)) { ++counts[key]; continue; }
        counts.insert(key, 1);
        firstAt.insert(key, out.size());
        out << noCount + line;
    }
    flushCounts();
    if (out.size() > maxLines) {
        const qsizetype dropped = out.size() - maxLines;
        out = out.mid(dropped);
        out.prepend(QString("(%1 earlier lines omitted)").arg(dropped));
    }
    return out.join('\n') + '\n';
}

static QString reportActivity(const QString &logDir, int maxLines)
{
    QFile f(logDir + "/WinnowLog.txt");
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return "(No activity log.)\n";
    const qint64 tailBytes = 512 * 1024;            // far more than maxLines needs
    if (f.size() > tailBytes) f.seek(f.size() - tailBytes);
    QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
    if (f.size() > tailBytes && !lines.isEmpty()) lines.removeFirst();   // partial line
    QStringList out;
    for (const QString &line : lines) {
        if (line.mid(19).trimmed().isEmpty()) continue;  // bare timestamp (old spacers)
        out << line;
    }
    return out.mid(qMax<qsizetype>(0, out.size() - maxLines)).join('\n') + '\n';
}

static QString reportCrash(const QString &logDir, int days, qint64 maxBytes)
{
/*
    Every Winnow crash or hang record from the last `days` days, newest first; the newest
    in full (first maxBytes), the rest by name. Looked for in:

    - Winnow's own records, <AppData>/Log/Crash/Winnow_*.txt (Utilities/crashhandler.h;
      written on Windows and Linux).
    - macOS: ~/Library/Logs/DiagnosticReports/Winnow*.ips|.crash.
    - Windows Error Reporting, in BOTH the user's %LOCALAPPDATA% and the machine's
      %ProgramData% (Windows 10 often files an app crash under ProgramData), in
      ReportArchive and ReportQueue, AppCrash_Winnow* and AppHang_Winnow* (a freeze
      ended by the user is filed as a hang). Each folder holds a UTF-16 Report.wer.
      ProgramData may not be readable by the user; a folder that cannot be listed is
      simply empty here.
*/
    const QDateTime since = QDateTime::currentDateTime().addDays(-days);
    QFileInfoList found;
    QStringList searched;
    auto addFiles = [&](const QString &dir, const QStringList &patterns) {
        searched << dir;
        for (const QFileInfo &f : QDir(dir).entryInfoList(patterns, QDir::Files))
            if (f.lastModified() >= since) found << f;
    };

    addFiles(logDir + "/Crash", {"Winnow_*.txt"});
#if defined(Q_OS_MAC)
    addFiles(QDir::homePath() + "/Library/Logs/DiagnosticReports",
             {"Winnow*.ips", "Winnow*.crash"});
#elif defined(Q_OS_WIN)
    QString programData = qEnvironmentVariable("ProgramData");
    if (programData.isEmpty()) programData = "C:/ProgramData";
    for (const QString &root : {qEnvironmentVariable("LOCALAPPDATA"), programData}) {
        if (root.isEmpty()) continue;
        for (const QString &sub : {QStringLiteral("ReportArchive"),
                                   QStringLiteral("ReportQueue")}) {
            const QString dir = QDir::fromNativeSeparators(root)
                                + "/Microsoft/Windows/WER/" + sub;
            searched << dir;
            const QFileInfoList dirs =
                QDir(dir).entryInfoList({"AppCrash_Winnow*", "AppHang_Winnow*"},
                                        QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QFileInfo &d : dirs) {
                QFileInfo report(d.filePath() + "/Report.wer");
                if (report.exists() && report.lastModified() >= since) found << report;
            }
        }
    }
#endif

    if (found.isEmpty()) {
        QString r = QString("(No Winnow crash or hang record in the last %1 days.)\n"
                            "Looked in:\n").arg(days);
        for (const QString &dir : searched) r += "  " + dir + "\n";
#if defined(Q_OS_WIN)
        r += "Windows keeps no record of a freeze ended from Task Manager, and may keep "
             "none of a crash (privacy settings, policy, Disk Cleanup).\n";
#endif
        return r;
    }

    std::sort(found.begin(), found.end(), [](const QFileInfo &a, const QFileInfo &b) {
        return a.lastModified() > b.lastModified();
    });
    // A WER record's name is its folder's (AppCrash_... / AppHang_...).
    auto nameOf = [](const QFileInfo &f) {
        return f.fileName() == "Report.wer" ? QFileInfo(f.path()).fileName() : f.fileName();
    };

    QString r;
    r += QString::number(found.size())
         + (found.size() == 1 ? " record" : " records") + ", newest first:\n";
    for (const QFileInfo &f : found)
        r += "  " + f.lastModified().toString("yyyy-MM-dd hh:mm:ss") + "  " + nameOf(f)
             + "\n";
    r += "\n";

    const QFileInfo newest = found.first();
    QFile f(newest.filePath());
    if (!f.open(QIODevice::ReadOnly))
        return r + "(" + nameOf(newest) + " could not be read.)\n";
    QByteArray data = f.read(maxBytes);
    QString text;
    if (data.startsWith("\xFF\xFE"))            // Report.wer is UTF-16LE with a BOM
        text = QString::fromUtf16(reinterpret_cast<const char16_t *>(data.constData() + 2),
                                  (data.size() - 2) / 2);
    else
        text = QString::fromUtf8(data);
    QString header = nameOf(newest) + "  "
                     + newest.lastModified().toString("yyyy-MM-dd hh:mm:ss");
    if (f.size() > maxBytes) header += QString("  (first %1 KB)").arg(maxBytes / 1024);
    return r + header + "\n" + text + "\n";
}

QString MW::prepareReport(bool hideFolders)
{
/*
    Write <AppData>/Log/Report/WinnowReport.txt (see ISSUE REPORT above) and return its
    path, or an empty string when it cannot be written.
*/
    if (G::isLogger) G::log("MW::prepareReport");

    const int reportSessions = 3;
    const int reportIssueLines = 600;
    const int reportActivityLines = 200;
    const int reportCrashDays = 7;
    const qint64 reportCrashBytes = 256 * 1024;

    const QString logDir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/Log";
    const QString reportDir = logDir + "/Report";
    QDir(reportDir).removeRecursively();
    QDir().mkpath(reportDir);

    // Every section: a blank line, a rule, the title, a rule.
    const QString rule = QString(100, '=');
    auto section = [&](const QString &title) {
        return "\n" + rule + "\n" + title + "\n" + rule + "\n";
    };
    QString r;
    r += rule + "\n"
         + "WINNOW ISSUE REPORT   "
         + QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss") + "\n"
         + issueSystemInfo() + "\n"
         + rule + "\n";
    r += section("ISSUES   last " + QString::number(reportSessions) + " sessions; "
                 "\"12x\" = the same issue 12 times (the first is shown)");
    r += reportIssues(logDir, reportSessions, reportIssueLines);
    r += section("RECENT ACTIVITY   last " + QString::number(reportActivityLines) + " lines");
    r += reportActivity(logDir, reportActivityLines);
    r += section("CRASH AND HANG RECORDS   last " + QString::number(reportCrashDays)
                 + " days; the newest in full");
    r += reportCrash(logDir, reportCrashDays, reportCrashBytes);

    /* Privacy: home folder as "~", crash-report device IDs hidden, and with hideFolders
       no folder names at all (see REPORT PRIVACY in Log/issue.cpp). */
    r = Issue::redactReport(r, QDir::homePath(), hideFolders);

    const QString path = reportDir + "/WinnowReport.txt";
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return QString();
    f.write(r.toUtf8());
    return path;
}

void MW::mailLogs()
{
    // Help > Logs > Mail logs: the report, folder names kept (it goes to the developer)
    mailReport(false);
}

void MW::mailReport(bool hideFolders)
{
/*
    Compose an email to the Winnow developer with the issue report (WinnowReport.txt,
    from prepareReport) attached. The email
    opens in the user's mail app for them to add a note and send; nothing is sent
    automatically.

    A mailto: URL cannot attach files (clients ignore the attachment parameter), so
    attachments need a native path:
        - macOS:   AppleScript, but ONLY for the default mail app, when it is Apple Mail
                   or Microsoft Outlook. Driving Mail regardless sent reports from
                   whatever account Mail had (someone else's) or left them in an
                   unconfigured Mail's Outbox.
        - Windows: Simple MAPI (MAPISendMail) attaches in the default client.
    Otherwise (another default mail app on macOS, Linux, MAPI unavailable) the report
    folder is revealed and a pre-filled mailto: asks the user to attach the file.
*/
    if (G::isLogger) G::log("MW::mailReport");

    const QString to = "winnowimageviewer@outlook.com";
    const QString subject = "Winnow issue report";
    const QString reportPath = prepareReport(hideFolders);
    if (reportPath.isEmpty()) {
        G::popup->showPopup("Unable to write the Winnow issue report.", 3000);
        return;
    }
    const QStringList logPaths{reportPath};
    const QString bodyText = "Replace this text with what's on your mind - thanks Rory.";

    // Reveal the report folder and open a pre-filled email in the default mail app,
    // asking the user to attach the files.
    auto revealAndMailto = [&] {
        revealInFileBrowser(reportPath);
        const QString body = bodyText;
        QByteArray url = "mailto:" + to.toUtf8()
                       + "?subject=" + QUrl::toPercentEncoding(subject)
                       + "&body=" + QUrl::toPercentEncoding(body);
        if (!QDesktopServices::openUrl(QUrl::fromEncoded(url)))
            G::popup->showPopup("Unable to open your mail app. Please email the file in "
                                "the folder shown to " + to, 5000);
    };

#if defined(Q_OS_MAC)
    /* Apple Mail and Microsoft Outlook (classic and New Outlook, verified on 16.115)
       can be scripted to attach the file; any other default mail app gets mailto:. */
    const QString mailApp = Mac::defaultMailAppId();
    const bool isMail = mailApp.compare("com.apple.mail", Qt::CaseInsensitive) == 0;
    const bool isOutlook = mailApp.compare("com.microsoft.Outlook", Qt::CaseInsensitive) == 0;
    if (!isMail && !isOutlook) {
        revealAndMailto();
        return;
    }

    QString body = bodyText;
    // AppleScript string literal: escape backslash and quote, newline as \n
    body.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n");
    QStringList args;
    if (isMail) {
        args << "-e" << "tell application \"Mail\"";
        args << "-e" << "set newMessage to make new outgoing message with properties "
                        "{subject:\"" + subject + "\", content:\"" + body + "\", visible:true}";
        args << "-e" << "tell newMessage";
        args << "-e" << "make new to recipient at end of to recipients with properties "
                        "{address:\"" + to + "\"}";
        for (const QString &path : logPaths) {
            args << "-e" << "make new attachment with properties {file name:(POSIX file \""
                            + path + "\")} at after the last paragraph of content";
        }
        args << "-e" << "end tell";
        args << "-e" << "activate";
        args << "-e" << "end tell";
    }
    else {
        args << "-e" << "tell application \"Microsoft Outlook\"";
        args << "-e" << "set newMessage to make new outgoing message with properties "
                        "{subject:\"" + subject + "\", plain text content:\"" + body + "\"}";
        args << "-e" << "make new to recipient at newMessage with properties "
                        "{email address:{address:\"" + to + "\"}}";
        for (const QString &path : logPaths) {
            args << "-e" << "make new attachment at newMessage with properties "
                            "{file:(POSIX file \"" + path + "\")}";
        }
        args << "-e" << "open newMessage";
        args << "-e" << "activate";
        args << "-e" << "end tell";
    }

    if (QProcess::execute("/usr/bin/osascript", args) != 0)
        revealAndMailto();
    else
        G::popup->showPopup("Add a note describing the issue, check the From address, "
                            "then click Send.", 4000);
#elif defined(Q_OS_WIN)
    // Simple MAPI attaches the logs to a new message in the default mail
    // client. mapi32.dll is loaded dynamically so the build needs no extra
    // link dependency; if it is missing we fall back to the manual path.
    typedef ULONG (PASCAL *LPMAPISENDMAIL)(LHANDLE, ULONG_PTR, lpMapiMessage, FLAGS, ULONG);
    HMODULE hMapi = LoadLibraryA("MAPI32.DLL");
    LPMAPISENDMAIL mapiSendMail = hMapi
        ? reinterpret_cast<LPMAPISENDMAIL>(GetProcAddress(hMapi, "MAPISendMail"))
        : nullptr;

    if (!mapiSendMail) {
        if (hMapi) FreeLibrary(hMapi);
        revealAndMailto();
        return;
    }

    // Simple MAPI is ANSI; keep every char buffer alive until the call returns.
    QByteArray toAddrBuf = ("SMTP:" + to).toLocal8Bit();
    QByteArray toNameBuf = to.toLocal8Bit();
    QByteArray subjectBuf = subject.toLocal8Bit();
    QString body = bodyText;
    QByteArray bodyBuf = body.replace("\n", "\r\n").toLocal8Bit();

    MapiRecipDesc recip = {};
    recip.ulRecipClass = MAPI_TO;
    recip.lpszName = toNameBuf.data();
    recip.lpszAddress = toAddrBuf.data();

    std::vector<QByteArray> pathBufs, nameBufs;
    pathBufs.reserve(logPaths.size());          // reserve so data() stays valid
    nameBufs.reserve(logPaths.size());
    std::vector<MapiFileDesc> files(logPaths.size());
    for (int i = 0; i < logPaths.size(); ++i) {
        pathBufs.push_back(QDir::toNativeSeparators(logPaths.at(i)).toLocal8Bit());
        nameBufs.push_back(QFileInfo(logPaths.at(i)).fileName().toLocal8Bit());
        files[i].nPosition = static_cast<ULONG>(-1);   // attach, not inline
        files[i].lpszPathName = pathBufs.back().data();
        files[i].lpszFileName = nameBufs.back().data();
    }

    MapiMessage msg = {};
    msg.lpszSubject = subjectBuf.data();
    msg.lpszNoteText = bodyBuf.data();
    msg.nRecipCount = 1;
    msg.lpRecips = &recip;
    msg.nFileCount = static_cast<ULONG>(files.size());
    msg.lpFiles = files.data();

    ULONG rc = mapiSendMail(0, static_cast<ULONG_PTR>(winId()), &msg,
                            MAPI_LOGON_UI | MAPI_DIALOG, 0);
    FreeLibrary(hMapi);

    if (rc != SUCCESS_SUCCESS && rc != MAPI_E_USER_ABORT)
        G::popup->showPopup("Unable to open the mail client to send the report.", 3000);
#else
    revealAndMailto();
#endif
}

QString MW::issueSystemInfo() const
{
/*
    The lines a bug report needs before anything else: which Winnow, on what. Used by
    reportIssue (GitHub form fields), prepareReport (WinnowReport.txt) and the issue log
    session line.
*/
    return "Winnow " + versionNumber + " (Qt " + QString(QT_VERSION_STR) + ", built for "
           + QSysInfo::buildCpuArchitecture() + ")\n"
           + QSysInfo::prettyProductName() + " (" + QSysInfo::currentCpuArchitecture() + ")";
}

void MW::reportIssue()
{
/*
    Help > Report issues or feedback. GitHub only accepts issues from signed-in
    accounts, and many users will not have one, so this offers two routes:

        - GitHub: opens the repo's bug_report issue form (.github/ISSUE_TEMPLATE) with
          the version and system fields pre-filled through the query string (an issue
          form fills a field whose id matches a query key). Logs cannot ride in the URL
          (GitHub caps it at about 8 KB), so the report file (prepareReport) is revealed
          for the user to drag into the form.
        - Email: mailReport(), which attaches the report itself where it can.

    "Hide folder names" (default on, since GitHub is public) passes hideFolders to the
    report for either route.
*/
    if (G::isLogger) G::log("MW::reportIssue");

    QMessageBox msgBox(this);
    msgBox.setWindowTitle("Report issues or feedback");
    msgBox.setText("How would you like to report a problem or send feedback?");
    msgBox.setInformativeText(
        "Report on GitHub: needs a free GitHub account. Opens a form in your browser with "
        "the Winnow version and your system filled in, and opens the folder with "
        "WinnowReport.txt so you can drag it into the form. Everything posted on GitHub "
        "is public.\n\n"
        "Send by Email: no account needed. Opens a new email to the Winnow developer "
        "with WinnowReport.txt attached. Nothing is sent until you click Send.\n\n"
        "WinnowReport.txt is a short text file: your Winnow version and system, recent "
        "Winnow warnings and activity, and any record of Winnow crashing or freezing "
        "in the past week. It names the image files involved, and file names can contain "
        "people's names. "
        "It never holds your photos, GPS locations, keywords, or copyright and "
        "contact details. Your home folder shows as \"~\" and device IDs are hidden.\n\n"
        "You can open WinnowReport.txt and read it before you send it.");
    QCheckBox *hideFoldersBox = new QCheckBox("Hide folder names in the report "
                                              "(file names are kept)");
    hideFoldersBox->setChecked(true);
    msgBox.setCheckBox(hideFoldersBox);
    QPushButton *githubBtn = msgBox.addButton("Report on GitHub", QMessageBox::AcceptRole);
    QPushButton *emailBtn = msgBox.addButton("Send by Email", QMessageBox::AcceptRole);
    msgBox.addButton(QMessageBox::Cancel);
    msgBox.setDefaultButton(githubBtn);
    msgBox.setIcon(QMessageBox::Question);
    msgBox.setStyleSheet(G::css);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(msgBox.winId(), G::backgroundColor);
#endif
    msgBox.exec();
    resetFocus();

    const bool hideFolders = hideFoldersBox->isChecked();
    if (msgBox.clickedButton() == emailBtn) {
        mailReport(hideFolders);
        return;
    }
    if (msgBox.clickedButton() != githubBtn) return;

    const QString version = versionNumber + " (Qt " + QString(QT_VERSION_STR) + ", "
                            + QSysInfo::buildCpuArchitecture() + " build)";
    const QString system = QSysInfo::prettyProductName() + " ("
                           + QSysInfo::currentCpuArchitecture() + ")";
    QByteArray url = "https://github.com/towhee/Winnow64/issues/new"
                     "?template=bug_report.yml"
                     "&version=" + QUrl::toPercentEncoding(version)
                     + "&system=" + QUrl::toPercentEncoding(system);

    // Reveal first, so the browser opens on top of the file browser window.
    const QString reportPath = prepareReport(hideFolders);
    if (!reportPath.isEmpty()) revealInFileBrowser(reportPath);
    if (!QDesktopServices::openUrl(QUrl::fromEncoded(url)))
        G::popup->showPopup("Unable to open the web browser.", 3000);
}

/* ---------------------------------------------------------------------------
   SHORTCUT COVERAGE

   Every function with a keyboard shortcut is supposed to have a menu item, so the menu
   bar documents the shortcuts.  That is a rule about the whole action table, and nothing
   enforced it: an action created with a bare addAction(this) and never added to a menu
   works perfectly and is invisible, which is how "A", "\", Alt+F5, Alt+C, Backspace and
   "?" all ended up unreachable at once.

   This walks the menu bar and reports what is missing.  It runs from
   Help > Diagnostics, and from --selftest (see MW::runSelfTest), where each hard failure
   also goes to stderr as a SHORTCUT COVERAGE FAIL line so ctest can fail on it.

   Hard failures (the mechanical rules):
     1. an action with a shortcut that no menu reaches
     2. a key sequence claimed by two actions -- Qt's QShortcutMap calls that an
        ambiguous overload and fires NEITHER, so both keys are dead

   Soft findings (reported, not failed): menu shortcuts with no obvious row in the
   Help > Winnow Shortcuts table.  That table is prose, hand-maintained and deliberately
   so -- "Shift 1 to 5", "Opt/Alt + 0 - 9" -- so this can only ever be a prompt to go and
   look, never a pass/fail.
   --------------------------------------------------------------------------- */

static void collectMenuActions(QMenu *menu, QSet<QAction *> &found, QSet<QMenu *> &visited)
{
    if (menu == nullptr || visited.contains(menu)) return;
    visited.insert(menu);
    for (QAction *a : menu->actions()) {
        if (a->isSeparator()) continue;
        found.insert(a);
        if (a->menu()) collectMenuActions(a->menu(), found, visited);
    }
}

/*  Reduce a key sequence, or a cell from the Shortcuts help table, to a comparable form:
    lower case, no spaces, the "Cmd/Ctrl" and "Opt/Alt" spellings folded onto one name,
    and the modifiers sorted so order does not matter. */
static QString normaliseKeyText(const QString &text)
{
    static const QHash<QString, QString> alias {
        {"cmd", "ctrl"}, {"command", "ctrl"}, {"meta", "ctrl"}, {"cmd/ctrl", "ctrl"},
        {"opt", "alt"},  {"option", "alt"},   {"opt/alt", "alt"},
        {"del", "delete"}, {"esc", "escape"}, {"return", "enter"},
        {"pagedown", "pgdown"}, {"pageup", "pgup"}, {"spacebar", "space"},
    };
    QString s = text.toLower().simplified();
    s.replace("page down", "pagedown");
    s.replace("page up", "pageup");
    s.remove(' ');
    QStringList parts = s.split('+', Qt::SkipEmptyParts);
    for (QString &p : parts) p = alias.value(p, p);
    parts.sort();
    return parts.join('+');
}

/*  One cell of the Shortcuts help table can stand for several keys.  The table is written
    for people, so it says "1 to 5", "Shift 6 to 0", "Cmd/Ctrl + 0 to 9", "E   or   Return
    / Enter", "[ / ]" -- expand those into the individual sequences, otherwise every key in
    a range reads as undocumented. */
static QStringList expandHelpShortcutCell(const QString &cell)
{
    QStringList out;
    /*  The digit ring, so "6 to 0" is 6 7 8 9 0 (the color labels) as well as "1 to 5"
        being 1 2 3 4 5. */
    static const QString ring = "1234567890";

    /*  A parenthesised gloss is for the reader, not part of the key: ". (period)". */
    static const QRegularExpression glossRe(R"(\s*\([^)]*\))");
    const QString cleaned = QString(cell).remove(glossRe);

    for (QString piece : cleaned.split(" or ", Qt::SkipEmptyParts)) {
        piece = piece.simplified();
        if (piece.isEmpty()) continue;

        /*  A range: an optional modifier prefix, then <char> to|- <char>.  The prefix
            keeps its "+" if it has one ("Cmd/Ctrl + 0 to 9"), and is bare in the older
            rows that omit it ("Shift 1 to 5"). */
        static const QRegularExpression rangeRe(
            R"(^(.*?)([0-9A-Za-z])\s*(?:to|-|–)\s*([0-9A-Za-z])$)");
        const QRegularExpressionMatch m = rangeRe.match(piece);
        if (m.hasMatch()) {
            QString prefix = m.captured(1).simplified();
            if (!prefix.isEmpty() && !prefix.endsWith('+')) prefix += "+";
            const int from = ring.indexOf(m.captured(2));
            const int to   = ring.indexOf(m.captured(3));
            if (from >= 0 && to >= 0) {
                for (int i = from; ; i = (i + 1) % ring.size()) {
                    out << prefix + ring.at(i);
                    if (i == to) break;
                }
                continue;
            }
        }

        /*  Alternatives written with slashes, but only when each side is a single token
            ("[ / ]", "C / L / W", "Return / Enter") -- never "Cmd/Ctrl", which is one
            modifier spelled two ways. */
        const QStringList slashed = piece.split('/', Qt::SkipEmptyParts);
        bool allSingleTokens = slashed.size() > 1;
        for (const QString &t : slashed)
            if (t.simplified().contains(' ') || t.simplified().isEmpty()) allSingleTokens = false;
        if (allSingleTokens && piece.contains(" / ")) {
            for (const QString &t : slashed) out << t.simplified();
            continue;
        }

        out << piece;
    }
    return out;
}

/*  The menu bar as text, so the report shows the structure the coverage rules are about
    -- and so "what is in the menus" is answerable without opening eleven menus. */
static void describeMenu(QMenu *menu, QTextStream &ts, int depth, QSet<QMenu *> &visited)
{
    if (menu == nullptr || visited.contains(menu)) return;
    visited.insert(menu);
    const QString pad(depth * 4, ' ');
    for (QAction *a : menu->actions()) {
        if (a->isSeparator()) { ts << pad << "    ---\n"; continue; }
        if (!a->isVisible()) continue;
        /*  Menu text can carry its key after a tab (the Develop and Slide Show
            mode-local keys), so show that where there is no QKeySequence. */
        const QStringList bits = a->text().split('\t');
        /*  QMenu paints the part after the tab as the shortcut column when there is one,
            in preference to shortcut() -- which is how one action shows two keys
            ("Toggle Pick\t`, P").  Follow the same order so this reads as the menu does. */
        QString key = bits.size() > 1
            ? bits.at(1)
            : a->shortcut().toString(QKeySequence::NativeText);
        ts << pad << "    " << QString(bits.first()).leftJustified(44, '.')
           << " " << key << "\n";
        if (a->menu()) describeMenu(a->menu(), ts, depth + 1, visited);
    }
}

QString MW::shortcutCoverage(bool reportFailures)
{
    if (G::isLogger) G::log("MW::shortcutCoverage");

    // What the menu bar reaches
    QSet<QAction *> inMenus;
    QSet<QMenu *> visited;
    for (QAction *a : menuBar()->actions()) {
        if (a->isSeparator()) continue;
        inMenus.insert(a);
        if (a->menu()) collectMenuActions(a->menu(), inMenus, visited);
    }

    // What the Shortcuts help table documents
    QSet<QString> documented;
    {
        QScrollArea scratch;
        Ui::shortcutsForm form;
        form.setupUi(&scratch);
        std::function<void(QTreeWidgetItem *)> walk = [&](QTreeWidgetItem *item) {
            const QString cell = item->text(1).trimmed();
            if (!cell.isEmpty())
                for (const QString &k : expandHelpShortcutCell(cell))
                    documented.insert(normaliseKeyText(k));
            for (int i = 0; i < item->childCount(); ++i) walk(item->child(i));
        };
        for (int i = 0; i < form.treeWidget->topLevelItemCount(); ++i)
            walk(form.treeWidget->topLevelItem(i));
    }

    // Internal keys, excluded from the user-facing documentation check only
    QSet<QAction *> internal;
    if (developerTestMenu) {
        QSet<QMenu *> devVisited;
        collectMenuActions(developerTestMenu, internal, devVisited);
    }

    QStringList orphans, clashes, undocumented;
    QHash<QString, QAction *> claimed;

    const QList<QAction *> all = findChildren<QAction *>();
    for (QAction *a : all) {
        const QList<QKeySequence> keys = a->shortcuts();
        if (keys.isEmpty()) continue;

        const QString name = a->objectName().isEmpty()
            ? a->text().split('\t').first() : a->objectName();
        const QString keyText = QStringList(
            [&]{ QStringList l; for (const QKeySequence &k : keys)
                 l << k.toString(QKeySequence::PortableText); return l; }()).join(", ");

        if (!inMenus.contains(a))
            orphans << QString("    %1  [%2]").arg(keyText, -28).arg(name);

        for (const QKeySequence &k : keys) {
            const QString portable = k.toString(QKeySequence::PortableText);
            if (claimed.contains(portable)) {
                QAction *other = claimed.value(portable);
                clashes << QString("    %1  [%2] and [%3]")
                    .arg(portable, -28)
                    .arg(other->objectName().isEmpty() ? other->text() : other->objectName())
                    .arg(name);
            }
            else claimed.insert(portable, a);

            /*  The Developer submenu is internal and hidden outside a Rory build, so its
                keys are deliberately not in the user-facing Shortcuts table. */
            if (inMenus.contains(a) && !internal.contains(a)
                && !documented.contains(normaliseKeyText(portable)))
                undocumented << QString("    %1  [%2]").arg(portable, -28).arg(name);
        }
    }

    orphans.sort();
    clashes.sort();
    undocumented.sort();

    QString rpt;
    QTextStream rs(&rpt);
    rs << "\nSHORTCUT COVERAGE\n" << QString(60, '-') << "\n\n";
    rs << "Actions carrying a shortcut : " << claimed.count() << " key sequences\n";
    rs << "Reachable from the menu bar : " << inMenus.count() << " actions\n\n";

    rs << "FAIL  shortcut with no menu item (" << orphans.count() << ")\n";
    rs << (orphans.isEmpty() ? QString("    none\n") : orphans.join("\n") + "\n");
    rs << "\nFAIL  key sequence claimed twice -- neither fires (" << clashes.count() << ")\n";
    rs << (clashes.isEmpty() ? QString("    none\n") : clashes.join("\n") + "\n");
    rs << "\nCHECK menu shortcut not found in Help > Winnow Shortcuts ("
       << undocumented.count() << ")\n";
    rs << (undocumented.isEmpty() ? QString("    none\n") : undocumented.join("\n") + "\n");

    rs << "\n\nMENU BAR\n" << QString(60, '-') << "\n";
    QSet<QMenu *> described;
    for (QAction *a : menuBar()->actions()) {
        if (a->isSeparator() || !a->isVisible()) continue;
        rs << "\n" << a->text() << "\n";
        describeMenu(a->menu(), rs, 0, described);
    }

    if (reportFailures) {
        for (const QString &o : orphans)
            fprintf(stderr, "SHORTCUT COVERAGE FAIL: no menu item for%s\n",
                    o.toLocal8Bit().constData());
        for (const QString &c : clashes)
            fprintf(stderr, "SHORTCUT COVERAGE FAIL: key claimed twice%s\n",
                    c.toLocal8Bit().constData());
        fflush(stderr);
    }

    return rpt;
}

void MW::diagnosticsShortcuts()
{
    diagnosticsReport(shortcutCoverage(false), "Winnow Diagnostics: Shortcut Coverage");
}
