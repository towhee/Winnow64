#include "Main/mainwindow.h"
#include "FocusStack/fs.h"
#include "Utilities/versionkey.h"
#include "Utilities/burstgroups.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <chrono>
#include <future>

namespace {
cv::Mat bgrFromDevelopImage(const QImage &img)
{
/*
    A develop render (Format_RGBX64 at 16 bit, Format_RGB888 at 8 bit, though the
    geometry and spot stages may hand back another format of the same depth) as an
    owned 3-channel BGR Mat of the same depth -- what cv::imread gives FSLoader.
*/
    cv::Mat bgr;
    if (img.isNull()) return bgr;
    if (img.depth() > 32) {
        const QImage c = img.convertToFormat(QImage::Format_RGBX64);
        const cv::Mat rgbx(c.height(), c.width(), CV_16UC4,
                           const_cast<uchar *>(c.constBits()), c.bytesPerLine());
        cv::cvtColor(rgbx, bgr, cv::COLOR_RGBA2BGR);
    }
    else {
        const QImage c = img.convertToFormat(QImage::Format_RGB888);
        const cv::Mat rgb(c.height(), c.width(), CV_8UC3,
                          const_cast<uchar *>(c.constBits()), c.bytesPerLine());
        cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
    }
    return bgr;
}
}  // namespace


void MW::focusStackFromSelection()
{
    QString srcFun = "MW::generateFocusStackFromSelection";
    if (G::isLogger || G::FSLog) G::log(srcFun, fsMethod);

    QStringList inputPaths;
    if (!dm->getSelectionOrPicks(inputPaths) || inputPaths.isEmpty()) {
        QString msg = "No images selected for focus stacking.";
        updateStatus(false, msg, srcFun);
        return;
    }

    generateFocusStack(inputPaths, fsMethod, /*isLocal*/true);
}

bool MW::askFocusStackGrouping(bool &autoGroup)
{
/*
    Called by MW::generateFocusStack each time a focus stack is triggered, from the
    menu or from an external launch (Lightroom). Asks how the images are to be split
    into stacks:

    - Auto Group: a new stack starts wherever the gap between exposures is 2 s or
      more (MW::groupFocusStacks). Several fast stacks can be selected together;
      stray single images are skipped.
    - One Stack: every image is stacked as one group, however far apart the
      exposures. This is how a slow stack (long exposures, flash recycle, manual
      focusing) is processed, and why it has to be selected on its own.

    The last choice is remembered (setting focusStackAutoGroup) as the default
    button. Returns false if the user cancels.
*/
    autoGroup = settings->value("focusStackAutoGroup", true).toBool();

    QMessageBox box(QMessageBox::Question, tr("Focus Stack"),
                    tr("Group the images into stacks by the interval between "
                       "exposures?"),
                    QMessageBox::Cancel, this);
    box.setInformativeText(
        tr("<p><b>Auto Group</b>: a new stack starts wherever exposures are 2 seconds "
           "or more apart. Select several stacks at once and each is processed in "
           "turn. Images that are not part of a stack are skipped.</p>"
           "<p><b>One Stack</b>: all the images are stacked together, however long "
           "between exposures. Use this for a slow stack, and select only that "
           "stack.</p>"));
    QPushButton *autoBtn = box.addButton(tr("Auto Group"), QMessageBox::AcceptRole);
    QPushButton *oneBtn = box.addButton(tr("One Stack"), QMessageBox::AcceptRole);
    box.setDefaultButton(autoGroup ? autoBtn : oneBtn);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(box.winId(), G::backgroundColor);
#endif
    box.exec();

    if (box.clickedButton() == autoBtn) autoGroup = true;
    else if (box.clickedButton() == oneBtn) autoGroup = false;
    else return false;

    writeSetting("focusStackAutoGroup", autoGroup);
    return true;
}

void MW::groupFocusStacks(QList<QStringList> &groups, const QStringList &paths,
                          bool autoGroup)
{
/*
    Called by MW::generateFocusStack

    Rules:
    - Sort by created time (images without a valid created time are skipped)
    - autoGroup: the BURST rule (Utilities/burstgroups.h), the same one the Filters
      "Bursts" category uses: per camera, a gap of 2 s or more starts a new group
    - !autoGroup: one group of every image, whatever the gaps (a slow stack)
    - Only keep groups with 2+ items
*/

    const QString srcFun = "MW::groupFocusStacks";
    if (G::isLogger || G::FSLog) G::log(srcFun);

    struct Item {
        QString   path;
        QDateTime created;
        QString   camera;       // make|model: two bodies are never one stack
    };

    // --- Collect (path, created) and drop anything we can't resolve ----------
    QVector<Item> items;
    items.reserve(paths.size());

    for (const QString &path : paths)
    {
        QDateTime t;
        QString camera;

        const int r = dm->rowFromKey(path);
        if (r >= 0) {
            t = dm->index(r, G::CreatedColumn).data().toDateTime();
            camera = dm->index(r, G::CameraMakeColumn).data().toString() + '|'
                     + dm->index(r, G::CameraModelColumn).data().toString();
        } else {
            /*
                External launch (e.g. from Lightroom): the files are not in the
                DataModel, so parse the created date directly. The bundled
                exiftool wrapper is unreliable here because the external app's
                launch environment lacks the PATH/perl it needs, so use the
                native C++ metadata parser instead.
            */
            QFileInfo fileInfo(path);
            metadata->loadImageMetadata(fileInfo, r, dm->instance,
                                        true, false, false, false, srcFun, true);
            t = metadata->m.createdDate;
            camera = metadata->m.make + '|' + metadata->m.model;
        }

        if (!t.isValid()) {
            QString msg = "Skipping (invalid Created DateTimeOriginal):" + path;
            qDebug().noquote() << srcFun << msg;
            if (G::isLogger || G::FSLog) G::log(srcFun, msg);
            continue;
        }

        items.push_back({path, t, camera});
    }

    if (items.isEmpty()) {
        QString msg = "No valid images (Created date missing).";
        updateStatus(false, msg, srcFun);
        if (G::isLogger || G::FSLog) G::log(srcFun, msg);
        return;
    }

    // --- Group: the burst rule, or every image as one slow stack ---------------
    if (!autoGroup) {
        if (items.size() >= 2) {
            std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
                if (a.created == b.created) return a.path < b.path;
                return a.created < b.created;
            });
            QStringList all;
            for (const Item &it : std::as_const(items)) all << it.path;
            groups.push_back(all);
        }
    }
    else {
        QVector<BurstGroups::Frame> frames;
        frames.reserve(items.size());
        for (const Item &it : std::as_const(items))
            frames.append({it.created.toMSecsSinceEpoch(), it.camera,
                           BurstGroups::nameKey(it.path)});
        const BurstGroups::Result r = BurstGroups::group(frames);
        // each group in capture order, groups in burst-number (time) order
        QVector<QVector<int>> members(r.bursts);
        for (int i = 0; i < items.size(); ++i)
            if (r.id.at(i) > 0) members[r.id.at(i) - 1].append(i);
        for (QVector<int> &m : members) {
            std::sort(m.begin(), m.end(), [&items](int a, int b) {
                if (items.at(a).created == items.at(b).created)
                    return items.at(a).path < items.at(b).path;
                return items.at(a).created < items.at(b).created;
            });
            QStringList g;
            for (int i : std::as_const(m)) g << items.at(i).path;
            groups.push_back(g);
        }
    }

    if (false) return;

    QString msg;
    for (int gi = 0; gi < groups.size(); ++gi) {
        msg = "FocusStack Group " + QString::number(gi + 1);
        if (G::FSLog) G::log(srcFun, msg);
        // qDebug().noquote() << "---- FocusStack Group" << (gi + 1) << "----";
        for (const QString &p : groups[gi]) {
            const int r = dm->rowFromKey(p);
            const QDateTime t = (r >= 0)
                                    ? dm->index(r, G::CreatedColumn).data().toDateTime()
                                    : QDateTime();

            const QString hhmmsszzz = t.isValid()
                                          ? t.time().toString("HH:mm:ss:zzz")
                                          : QString("??:??:??:???");

            // qDebug().noquote() << " " << p << " [" << hhmmsszzz << "]";
            msg = hhmmsszzz + " " + p;
        }
    }
}

void MW::generateFocusStack(const QStringList paths,
                            QString method,
                            const bool isLocal)
{
/*
    - Create worker thread with class instantiation fs.
    - Initiate fs
    - Finish fs code
    - Start worker thread

    Called locally from MW::focusStackFromSelection()
    Called remotely from MW::handleStartupArgs() from Lightroom

    Folder structure:

    remoteFolder            Source stack images (any file format), srcFolder
        inputFolder         "FocusStack" if remote, srcFolder if local
            grpFolder       Working folder for each group
                source      Developed slices (16-bit tiff), the stacker's input
                align       Aligned color pngs
                depth       Depth map and diagnostics
                fusion      Fused results when testing

    inputFolder contains the input focus stack images (any format Winnow reads)
    srcFolder is where to save the fused result image
        - if local, srcFolder = inputFolder
        - if remote, srcFolder = inputFolder parent = Lightroom folder
*/
    QString srcFun = "MW::generateFocusStack";
    if (G::isLogger || G::FSLog) G::log(srcFun, "method = " + method);

    // Auto group by interval between exposures, or one (slow) stack?
    bool autoGroup = true;
    if (!askFocusStackGrouping(autoGroup)) return;

    /*
        Group before the worker thread and FS exist, so finding no stack returns
        without leaking them (or announcing that stacking has started).
    */
    QList<QStringList> groups;
    groupFocusStacks(groups, paths, autoGroup);

    // No stacks found
    if (groups.empty()) {
        QString msg = autoGroup
            ? "Unable to find any focus stacks"
            : "Unable to focus stack: at least two images with a created date are needed";
        if (G::isLogger || G::FSLog) G::log(srcFun, msg);
        G::popup->showPopup(msg);
        return;
    }

    QString msg =
        "<p>Focus stacking initiated.</p>"
        "View progress on the bottom status progress bar.<br>"
        "Press \"ESC\" to abort focus stacking.<br>"
        "You can continue to use Winnow while the focus stack is processed."
        ;
    G::popup->showPopup(msg, 7000);

    /*
        No need to force the status progress bar visible: Progress shows its own
        container as soon as the FocusStack row is painted (updateProgress below),
        even when the folder is empty and MW::nullFiltration / MW::reset have
        cleared the other rows.
    */

    // --------------------------------------------------------------------
    // Create worker thread + FS fs object
    // --------------------------------------------------------------------
    fsThread = new QThread(this);
    // QThread *fsThread = new QThread(this);
    fsPipeline = new FS();
    fsPipeline->moveToThread(fsThread);
    // local req'd for lamda
    FS *fs = fsPipeline.data();

    // When the thread starts → run the FS pipeline
    connect(fsThread, &QThread::started, fs, [this, fs]() // Capture 'this' instead of 'fsThread'
            {
                fs->run();
                QMetaObject::invokeMethod(fsThread, "quit", Qt::QueuedConnection);
            });

    // Abort
    connect(this, &MW::abortFocusStack, fs, &FS::requestAbort, Qt::DirectConnection);

    // Status update
    connect(fs, &FS::updateStatus, this, &MW::updateStatus);

    // Progress update
    connect(fs, &FS::progress, this, [this](int current, int total) {
            progress->updateProgress(progressFocusStackRow, current, total,
                                     G::progressFocusStackColor);
    }, Qt::QueuedConnection);

    // cleanup when finished
    connect(fsThread, &QThread::finished, fs, &QObject::deleteLater);
    connect(fsThread, &QThread::finished, fsThread,   &QObject::deleteLater);

    // --------------------------------------------------------------------
    // Initialize fs
    // --------------------------------------------------------------------

    method = "DMap";                    // Only "DMap" for now (set in pref)

    fs->o.method = method;
    fs->o.isLocal = isLocal;
    fs->o.enableOpenCL = true;
    fs->o.localAlign = fsLocalAlign;    // Preferences > Focus Stack Utility
    // fs->o.removeTemp = fsRemoveTemp;    // for debugging (set in pref)

    // Stacks found above (MW::groupFocusStacks)
    fs->groups = groups;

    /*
    Edits still batching across a multi-image selection have not reached the
    sidecars yet, and the render below reads each slice's STORED recipe. Flush
    first, as MW::prepareExport does, or a slider change made just before
    stacking would be missing from every slice but the current one.
    */
    if (developProperties) {
        developProperties->flushPropagation();
        developProperties->flushAll();
    }

    /*
    Snapshot the metadata for every slice now, while we are on the GUI thread
    and the DataModel still describes these files. developDecoder hands each
    snapshot to the render, so it never re-queries the live DataModel. This lets
    the user navigate to other folders while the stack processes.

    A version key (path/#vN) is not a file, so it is not snapshotted here: the
    render reads it from the DataModel, as the exporter does.
    */
    fs->metaSnapshot.clear();
    for (const QStringList &group : std::as_const(fs->groups)) {
        for (const QString &p : group) {
            if (fs->metaSnapshot.contains(p) || VersionKey::isVersion(p)) continue;
            QFileInfo fileInfo(p);
            int row = dm->proxyRowFromKey(p);
            metadata->loadImageMetadata(fileInfo, row, dm->instance,
                                        true, true, false, true, srcFun);
            fs->metaSnapshot.insert(p, metadata->m);
        }
    }

    /*
    DEVELOP RENDER. A slice is loaded from its develop rendering -- the same full
    recipe render an export produces (MW::developPixelSource) -- rather than from
    the browse decode or the file on disk, so the stack is built from what the user
    sees in Develop: edits, masks, spots and geometry, and a raw from Winnow's
    sensor render. 16-bit, so the fused TIFF keeps the develop precision.

    Which slices: every raw (and any other format OpenCV cannot read), every
    version, and any other image with a stored develop recipe. An image that was
    never developed renders with default settings. An unedited JPEG/TIFF/PNG is
    still read straight from disk -- its file already IS its develop render, and
    the direct read keeps a 16-bit TIFF at full depth (the develop path would come
    in through an 8-bit decode).

    FS::prepareSources writes each render to grpFolder/source as a 16-bit TIFF and
    the stacker reads only those files. A raw must render from its SENSOR data
    (requireSensor): if that decode fails the stack aborts with the file named,
    instead of quietly stacking the embedded previews (which is how an OM-1 stack
    came out at 3200x2400).

    PER GROUP, all or nothing: one develop-rendered slice makes the whole group
    develop-rendered, so every slice in a stack has the same bit depth and the same
    rendering. Fusion takes its output depth from slice 0.

    Everything the render needs from the DataModel -- metadata, EXIF rotation -- is
    captured here on the GUI thread, like metaSnapshot above, so the user can leave
    the folder while the stack runs. The recipe itself comes from the sidecar.
    */
    fs->developPaths.clear();
    QHash<QString, int> degreesSnap;
    if (developProperties) {
        const QStringList cvReadable = {"tif", "tiff", "jpg", "jpeg", "png"};
        for (const QStringList &group : std::as_const(fs->groups)) {
            bool develop = false;
            for (const QString &p : group) {
                const QString ext = QFileInfo(p).suffix().toLower();
                if (!cvReadable.contains(ext) || VersionKey::isVersion(p) ||
                    !developProperties->developBlobFor(p).isEmpty()) {
                    develop = true;
                    break;
                }
            }
            if (!develop) continue;
            for (const QString &p : group) {
                fs->developPaths.insert(p);
                if (dm->proxyRowFromKey(p) >= 0) {
                    degreesSnap.insert(p, developOrientationDegrees(WorkingImage(), p));
                }
                else {
                    /* Not in the model (external launch): the same rule from the
                       file's own EXIF. */
                    const ImageMetadata &m = fs->metaSnapshot[p];
                    int degrees = m.rotationDegrees;
                    if (m.orientation == 3)      degrees += 180;
                    else if (m.orientation == 6) degrees += 90;
                    else if (m.orientation == 8) degrees += 270;
                    if (degrees > 360) degrees -= 360;
                    degreesSnap.insert(p, degrees);
                }
            }
        }
    }

    /*
    Runs on the FS worker thread. The render is started on the GUI thread (it owns
    the recipe capture and the mask prerequisites) and runs on developRenderPool,
    calling back on the GUI thread; the worker waits for the result, which is why
    this cannot be a BlockingQueuedConnection -- that would park the GUI thread
    the render's own callbacks need. The wait polls the abort flag,
    so ESC and quit (closeEvent aborts, then waits on fsThread) never hang on a
    render still in flight.
    */
    fs->developDecoder = [this, meta = fs->metaSnapshot, degreesSnap]
        (const QString &p, const std::atomic_bool *abort) -> cv::Mat
    {
        auto result = std::make_shared<std::promise<QImage>>();
        std::future<QImage> rendered = result->get_future();
        const ImageMetadata m = meta.value(p);
        const int degrees = degreesSnap.value(p, -1);
        QMetaObject::invokeMethod(this, [this, p, m, degrees, result]() {
            developPixelSource(p, /*want16Bit*/true, OutputTransform::Space::sRGB,
                [result](bool ok, const QImage &out) {
                    result->set_value(ok ? out : QImage());
                },
                m.fPath.isEmpty() ? nullptr : &m, degrees, /*requireSensor*/true);
        }, Qt::QueuedConnection);

        while (rendered.wait_for(std::chrono::milliseconds(100)) !=
               std::future_status::ready) {
            if (abort && abort->load(std::memory_order_relaxed)) return cv::Mat();
        }
        return bgrFromDevelopImage(rendered.get());
    };

    // --------------------------------------------------------------------
    // Finished
    // --------------------------------------------------------------------

    connect(fs, &FS::finished, this, [=, this](bool success, bool aborted,
                                              const QString &failReason) {
        QString msg;

        // clear progress (Progress hides its container if no other row is live)
        progress->clearProgress(progressFocusStackRow);

        /*
        Every stack written this run -- one per group. ALL of them go into the
        DataModel, not just the first: a selection spanning several stacks writes
        several results, and inserting only fsFusedPaths.first() left the rest on
        disk but missing from the thumbnails. This also runs when a later group
        fails or the user aborts, because the stacks finished before that are
        already on disk.
        */
        const QStringList fusedPaths = G::fsFusedPaths;
        auto showFused = [&]() {
            if (fusedPaths.isEmpty()) return;
            if (isLocal) {
                insertFiles(fusedPaths);
                /* In the Library, catalog the stacks and refresh the Filter panel
                   now. See MW::catalogCreatedFilesThenRefreshLibrary. */
                if (G::scope == G::Scope::Catalog) catalogCreatedFilesThenRefreshLibrary();
            } else {
                folderAndFileSelectionChange(fusedPaths.first(), "FS::threadFinished");
            }
            fsTree->updateCount();
            bookmarks->updateCount();
        };

        // aborted or failed
        if (!success) {
            showFused();
            if (aborted) {
                // User pressed ESC
                msg = "Focus stacking was aborted.";
                if (G::FSLog) G::log(srcFun, msg);
                updateStatus(false, msg);
                G::popup->showPopup(msg, 5000);
            } else {
                /* Failure. FS::fail already logged its reason as an issue; show it
                   here, since FS's own status messages are silenced. */
                msg = failReason.isEmpty() ? "Focus stacking failed." : failReason;
                if (G::FSLog) G::log(srcFun, msg);
                updateStatus(false, msg);
                G::popup->showPopup(msg, 5000);
                if (failReason.isEmpty()) G::issue("Error", msg, "MW::generateFocusStack");
            }
            return;
        }

        // Evaluate we have a result path
        if (fusedPaths.isEmpty()) {
            msg = "Focus stacking failed: No output path found.";
            if (G::FSLog) G::log(srcFun, msg);
            updateStatus(false, msg);
            G::issue("Error", msg, "MW::generateFocusStack");
            return;
        }

        // Update UI with the new files
        showFused();

        // Handle Success
        QString nGroups = QVariant(fusedPaths.count()).toString();
        if (nGroups == "1") msg = nGroups + " focus stack completed";
        else msg = nGroups + " focus stacks completed";
        if (G::FSLog) G::log(srcFun, msg);
        G::popup->showPopup(msg, 3000);

    }, Qt::QueuedConnection);

    if (fsThread->isRunning()) return;


    // --------------------------------------------------------------------
    // Start
    // --------------------------------------------------------------------

    fsThread->start();
}

void MW::copyFocusStackWinnetPath()
{
    QString winnetPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    winnetPath += "/Winnets/FocusStack";
    QApplication::clipboard()->setText(winnetPath);
    QString msg = "Copied \"" + winnetPath + "\" to the clipboard";
    G::popup->showPopup(msg, 3000);
}
