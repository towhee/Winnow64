#include "Main/mainwindow.h"
#include "Utilities/msgbox.h"
#include "Utilities/versionkey.h"
#include "Utilities/cloudroots.h"
#include "Cache/devpreviewcache.h"
#include "ImageFormats/Raw/rawformat.h"
#include "Utilities/volumeinfo.h"
#include "Main/devpreviewpolicy.h"
#include <QtConcurrent>
#include <QFutureWatcher>

/*
    BUILDING devPreviews FOR IMAGES THAT ARE NOT OPEN IN DEVELOP

    A devPreview is normally a byproduct: the develop render already happened, so writing
    one is a scale plus a JPEG encode. That covers the image on screen and nothing else.
    Every image edited in an earlier session, and every target of a multi-image paste, has
    a recipe but no render -- so no preview, so the grid shows the camera thumbnail
    and the loupe has to decode the raw.

    Closing that gap means DECODING AND RENDERING an image purely to cache it, which is
    exactly what the byproduct rule exists to avoid. So it never happens unasked: either
    the user runs Develop > Developed Previews > Build, or they turn on "Build developed
    previews in background" and accept the cost. The background half is further confined
    to folders under catalog management -- see queueBackgroundDevPreviewBuild -- because a
    preview is keyed on the image's path, and a camera card's paths do not survive ingest.

    TWO POPULATIONS ARE BUILT, and the second is much the larger:

      edited      an image with a develop recipe, keyed on the hash of that recipe. This is
                  the original purpose above -- usually a handful of images per folder.
      unedited    ANY raw Winnow has a sensor decoder for, keyed on the renderer instead
                  (Metadata::defaultRenderKey). What gets cached is the DEFAULT RENDER: the
                  pipeline run with identity adjustments, which is what the user would see
                  on entering Develop without touching a slider.

    The second exists purely for browsing speed. With it cached, the loupe serves a raw from
    a JPEG decode instead of a demosaic (ImageDecoder::loadDevPreview), so an unedited raw
    folder browses like a folder of JPEGs -- and it shows WINNOW's rendering of the sensor
    data rather than the camera's embedded JPEG. The cost is paid once, up front, and it is
    steep: a thousand-raw folder is a thousand full decodes and composites, run one at a
    time, so hours rather than seconds. That trade -- a long one-off build for permanently
    fast browsing -- is the whole point, and it is why the preference is off by default.

    ONLY THE LARGE TIER FOR AN UNEDITED RAW. The 256px grid thumbnail lives in the image's
    XMP sidecar, and an image the user never edited should not gain a sidecar as a side
    effect of a cache fill. The grid keeps the camera-embedded thumbnail, which was already
    read during the metadata pass and is no slower. See devPreviewStore.

    ONE AT A TIME, ON THE EXISTING ENGINE. The work is done by MW::developPixelSource --
    the exporter's render path -- which already stages a full-resolution render correctly:
    the GUI thread owns the datamodel reads, the stored-recipe capture, the orientation
    and the mask prerequisites, while the decode and the composite run on
    developRenderPool. Reusing it means the builder cannot drift from what an export or a
    real develop render produces.

    PROGRESS IS A STATUS-BAR ROW, not a popup. A build is minutes of rendering the user is
    not waiting on -- they carry on browsing -- so it reports where the other background
    work reports (Metadata, Raw Denoise, Demosaicing), not under a popup parked over the
    image. Only a run the user explicitly asked for says anything when it ends.

    Images are processed strictly sequentially -- the next one starts when the previous
    one's render returns. That is what keeps the builder inside the raw-decoder
    concurrency budget (see ImageCache::rawDecodeLimit and the memory-overrun history
    behind it): one in-flight scene-linear decode, whatever the folder size. It also
    means a long build never competes with the image the user is looking at.
*/

void MW::buildDevPreviews(const QStringList &paths, const QString &src)
{
/*
    Queue devPreviews for paths that should have one and do not. Re-running after a partial
    build is free: everything already done is filtered out, so the queue only ever holds
    real work.

    TWO PASSES, ON TWO THREADS, because the two halves of "does this need building?" have
    very different costs:

      GUI thread   which key the image should carry (devPreviewBuildKey). Model reads and,
                   for the few edited images, a sidecar read. No I/O for the rest.
      worker       whether the cache already holds that key -- one SQLite query AND one
                   stat() per path (DevPreviewCache::contains).

    The second pass used to run here. That was survivable when only edited images were
    queued (a handful), but a background build now offers every raw in the folder: on the
    1000-image folders this feature exists for, that is a thousand queries and a thousand
    stats on the GUI thread, at the moment the folder finishes loading. Off-thread it costs
    the user nothing, and the build starting a beat later is invisible against a run
    measured in hours.
*/
    if (G::isLogger) G::log("MW::buildDevPreviews", src);
    if (!developProperties || !dm) return;

    QVector<QPair<QString, QString>> candidates;     // path + the key it should carry
    candidates.reserve(paths.count());
    const bool sync = (src == "sync");
    for (const QString &fPath : paths) {
        if (fPath.isEmpty()) continue;
        if (devPreviewBuildQueue.contains(fPath)) {
            if (sync) devPreviewBuildSyncPaths.insert(fPath);
            continue;
        }
        /* The in-flight render depicts the recipe it was dispatched with. A multi-image
           edit has just moved that recipe, so the render will be dropped by its key check
           -- queue the new one behind it, or the thumbnail is never rebuilt. */
        if (fPath == devPreviewBuildCurrent && !sync) continue;
        /* A file that cannot be opened -- its drive unplugged, or gone -- cannot be
           rendered; asking would only fill the log with failed sensor decodes. */
        {
            const int r = dm->rowFromKey(fPath);
            if (r >= 0 && dm->index(r, G::AvailabilityColumn).data().toInt()
                              != int(Catalog::Availability::Present)) continue;
        }
        const QString key = devPreviewBuildKey(fPath);
        if (key.isEmpty()) continue;                 // nothing to depict for this file
        candidates.append({fPath, key});
    }
    if (candidates.isEmpty()) {
        if (src == "menu" && G::popup)
            G::popup->showPopup("Every image already has a current developed preview.",
                                2000);
        releaseHeldDevelopIcons();      // a held thumbnail whose build was not queued
        return;
    }
    QStringList hopPaths;
    for (const auto &c : candidates) hopPaths << c.first;
    for (const QString &p : std::as_const(hopPaths)) devPreviewHopPaths.insert(p);

    /* Guard the hand-back: a folder change while this pass runs makes every path in it
       irrelevant, and MW::stop has already cleared the queue by then. */
    /* The Auto-settings batch holds its image's decoded base for this build (see
       MW::developPresetAutoSolve): tell it the request is real. */
    if (sync && !presetAutoThumbCandidate.isEmpty())
        for (const auto &c : candidates)
            if (c.first == presetAutoThumbCandidate) presetAutoThumbRequested = true;

    const int instance = dm->instance.load();
    QThreadPool::globalInstance()->start([this, candidates, src, instance, hopPaths]() {
        QStringList need;
        bool stopped = false;
        for (const auto &c : candidates) {
            /* Hand back even when stopping (nothing is started), so the hop set is
               emptied and a held thumbnail is released. */
            if (G::stop) { stopped = true; break; }
            /* The same, for a row the availability pass has not reached: a folder row
               reads Present until VolumeMonitor sees its drive go. One stat, off the GUI
               thread, beside the one contains() makes. */
            const QString file = VersionKey::sourceOf(c.first);
            if (!QFileInfo::exists(file)) continue;
            // nor a cloud placeholder: rendering it would download it (cloudroots.h)
            if (CloudRoots::isDataless(file)) continue;
            if (!DevPreviewCache::instance().contains(c.first, c.second.toLatin1()))
                need << c.first;
        }
        QMetaObject::invokeMethod(this, [this, need, src, instance, hopPaths, stopped]() {
            for (const QString &p : hopPaths) devPreviewHopPaths.remove(p);
            if (!stopped) startDevPreviewBuild(need, src, instance);
            /* Anything the cache check dropped (already current, folder changed) will
               not be built: stop holding its thumbnail. */
            releaseHeldDevelopIcons();
        });
    });
}

void MW::startDevPreviewBuild(const QStringList &paths, const QString &src, int instance)
{
/*
    GUI-thread continuation of buildDevPreviews: everything here needs the filtered list
    that the worker just produced.
*/
    if (G::isLogger) G::log("MW::startDevPreviewBuild", src);
    /* The Auto batch's held image came back from the cache check: if it is not to be
       built after all (already current, or the folder changed), stop holding for it.
       Assumes the batch's sync request is the one in the hop, which it is while a
       batch runs -- it is the only thing flushing targets. */
    if (presetAutoThumbHop && src == "sync") {
        presetAutoThumbHop = false;
        const bool gone = !dm || dm->instance.load() != instance;
        if (gone || !paths.contains(presetAutoThumbPath))
            releasePresetAutoThumb();
    }
    if (!dm || dm->instance.load() != instance) return;   // different folder now

    if (paths.isEmpty()) {
        if (src == "menu" && G::popup)
            G::popup->showPopup("Every image already has a current developed preview.",
                                2000);
        return;
    }
    /* A FLUSH INSIDE DEVELOP IS DEFERRED, NOT QUEUED. The flush provider asks for a build
       whenever it cannot write the loupe tier itself -- with the preview cap at Full,
       every time the settle render has not landed, so most edits. The Develop gate in
       devPreviewBuildNext would discard these (they are not "sync" targets), and nothing
       asks again: flushAll's topUpDevPreviews has already marked the image handled. The
       image then had a thumbnail but no devPreview, and Browse showed its file
       undeveloped -- uncropped after a crop. setOperationMode builds these on the way
       out. A "dropped" rebuild (DevPreviewCache::setDroppedHook -- the sweep can drop
       one while Develop is open) is held the same way, for the same reason, and so
       is the "reduced" rebuild after an Auto-settings batch (which runs in Develop). */
    /* EXCEPT A FLUSH OF AN IMAGE THE USER HAS LEFT (2026-11-16). Its live render is gone,
       so no settle render will top it up, and holding it until Develop is left kept the
       grid and the loupe showing the pre-edit picture for the rest of the session. The
       case that exposed it: crop image 4 with the Transform tool open, step to image 5
       -- every frame of 4 was rendered with the crop suppressed, so its flush declined,
       and 4 stayed uncropped in the filmstrip. Rendered now, as a multi-image edit
       target is (same cost: one builder render ahead of the next settle render). The
       image being edited stays deferred: its settle render, or leaving it, comes next. */
    QStringList build = paths;
    bool sync = (src == "sync");
    if ((src == "flush" || src == "dropped" || src == "reduced")
        && G::operationMode == G::OperationMode::Develop) {
        build.clear();
        for (const QString &fPath : paths) {
            if (src == "flush" && fPath != dm->currentKey) build << fPath;
            else devPreviewBuildDeferred.insert(fPath);
        }
        if (build.isEmpty()) return;
        sync = true;            // the only kind devPreviewBuildNext renders in Develop
    }

    /* AN autoDevPreviews PASS (src "auto") is for the position the user paused at. A
       nudge since it was queued (the user moved, so the timer is running again), or the
       preference going off, makes it stale: drop it rather than build for the old spot. */
    const bool isAuto = (src == "auto");
    const bool isBackground = (src == "background");
    if (isAuto && (!G::autoDevPreviews
                   || (autoDevPreviewTimer && autoDevPreviewTimer->isActive())))
        return;

    /* Auto work goes AHEAD of a background run (what is on screen beats the rest of the
       folder) but BEHIND anything the user asked for (a menu build, an edit target). */
    int at = 0;
    if (isAuto)
        while (at < devPreviewBuildQueue.count()
               && !devPreviewBackgroundPaths.contains(devPreviewBuildQueue.at(at)))
            ++at;
    for (const QString &fPath : std::as_const(build)) {
        if (sync) devPreviewBuildSyncPaths.insert(fPath);
        if (devPreviewBuildQueue.contains(fPath)) continue;
        if (fPath == devPreviewBuildCurrent && !sync) continue;
        if (isAuto) {
            devPreviewBuildQueue.insert(at++, fPath);
            autoDevPreviewPaths.insert(fPath);
        }
        else {
            devPreviewBuildQueue.append(fPath);
            if (isBackground) devPreviewBackgroundPaths.insert(fPath);
        }
    }
    if (devPreviewBuildQueue.isEmpty()) return;

    /* A QUIET run (auto only) shows no progress row. Anything else joining it is work
       the user can see the row for, so it turns the row on. */
    const bool running = devPreviewBuildTotal > 0;
    if (!isAuto && running && devPreviewBuildQuiet) {
        devPreviewBuildQuiet = false;
        if (progress) progress->showRow(progressDevPreviewRow, true);
    }

    /* A run is already going: it picks the new paths up in turn. Restarting it here would
       dispatch a second render beside the one in flight. */
    if (running && !devPreviewBuildCurrent.isEmpty()) {
        devPreviewBuildTotal = devPreviewBuildQueue.count() + devPreviewBuildDone + 1;
        updateDevPreviewBuildProgress();
        return;
    }

    devPreviewBuildTotal = devPreviewBuildQueue.count() + devPreviewBuildDone;
    devPreviewBuildFromMenu = (src == "menu");
    if (!running) devPreviewBuildQuiet = isAuto;
    /* Reveal the row EMPTY. updateProgress paints FromStart, so calling it here with
       item 0 would fill the first cell before anything has been rendered (and the whole
       bar when there is one image). devPreviewBuildNext paints each item as it starts. */
    if (progress && !devPreviewBuildQuiet) progress->showRow(progressDevPreviewRow, true);
    devPreviewBuildNext();
}

QString MW::devPreviewBuildKey(const QString &fPath) const
{
/*
    The devPreview key fPath SHOULD have, or empty when it should have none. Two kinds:

      edited      hash of the develop recipe (Metadata::devPreviewKey). Keyed on the recipe
                  rather than on the key stored in the sidecar, so an image edited by another
                  Winnow instance or on another machine is picked up too.
      unedited    a raw with a sensor decoder gets the DEFAULT RENDER key -- the image put
                  through the pipeline with identity adjustments. Caching that is what makes
                  browsing an unedited raw folder as fast as browsing JPEGs, since the loupe
                  then never demosaics.

    Anything else -- a JPEG, a raw with no sensor decoder -- returns empty. For those the
    file on disk already IS the default render, so a preview would be a re-encode of it: pure
    cost, no gain.

    The DevelopColumn is consulted rather than developBlobFor for the unedited case on
    purpose. developBlobFor -> stackFor reads the sidecar on first touch, and a background
    build over a 1000-raw folder would turn that into 1000 synchronous sidecar reads on the
    GUI thread. The column was filled from the same sidecars during the metadata read.
*/
    if (fPath.isEmpty() || !developProperties) return QString();

    const int row = dm ? dm->rowFromKey(fPath) : -1;
    const bool edited = row >= 0 &&
                        dm->index(row, G::DevelopColumn).data().toBool();

    /* Only an edited image pays the sidecar read. A recipe reset to identity reads back
       empty here and correctly falls through to the default render. */
    const QString blob = edited ? developProperties->developBlobFor(fPath) : QString();
    if (!blob.isEmpty()) return Metadata::devPreviewKey(blob, fPath);

    /* An unedited VERSION gets a default render of its own, under its own key. It cannot
       share the source's: the cache holds one entry per path, and an edited master's
       entry is its recipe, not the default render (ImageDecoder::loadDevPreview). */
    const QString src = VersionKey::sourceOf(fPath);
    if (!RawFormat::HasSensorDecoder(QFileInfo(src).suffix().toLower()))
        return QString();
    return Metadata::defaultRenderKey(fPath);
}

void MW::devPreviewBuildNext()
{
/*
    Render the next queued image. Runs one at a time; developPixelSource calls back on the
    GUI thread when the render lands, and that callback re-enters here.
*/
    if (G::isLogger) G::log("MW::devPreviewBuildNext");

    if (devPreviewBuildCancelled || devPreviewBuildQueue.isEmpty()) {
        devPreviewBuildFinish();
        return;
    }
    /* IN DEVELOP, ONLY MULTI-IMAGE EDIT TARGETS. A develop edit made with several images
       selected lands on images that have no render in memory, so without this their
       thumbnails fall back to the camera's until the user leaves Develop. Those few are
       rendered now; everything else (a background build of the whole folder, a menu
       build) waits, because developRenderPool has ONE thread and every one of those
       renders would sit in front of the user's own settle render.

       Never the image being edited: its previews come from the live render (the flush
       provider), and its path-keyed caches belong to the edit session. Its working image
       is pinned in WorkingImageCache (renderDevelopPreview), so decoding a target here
       cannot evict it. */
    if (G::operationMode == G::OperationMode::Develop) {
        const QString editing = dm ? dm->currentKey : QString();
        QStringList keep;
        for (const QString &p : std::as_const(devPreviewBuildQueue)) {
            if (devPreviewBuildSyncPaths.contains(p) && p != editing) keep << p;
            /* The user came back to it before it rendered: its own session takes over,
               and leaving Develop builds it if nothing else does. */
            else if (devPreviewBuildSyncPaths.contains(p)) {
                devPreviewBuildSyncPaths.remove(p);
                devPreviewBuildDeferred.insert(p);
            }
        }
        if (keep.count() != devPreviewBuildQueue.count()) {
            devPreviewBuildTotal -= devPreviewBuildQueue.count() - keep.count();
            devPreviewBuildQueue = keep;
            const QSet<QString> kept(keep.cbegin(), keep.cend());
            autoDevPreviewPaths.intersect(kept);
            devPreviewBackgroundPaths.intersect(kept);
        }
        if (devPreviewBuildQueue.isEmpty()) {
            devPreviewBuildFinish("paused while you are in Develop mode");
            return;
        }
    }

    /* SPECULATIVE WORK RE-CHECKS ITS CONDITIONS BEFORE EVERY IMAGE. An auto image needs
       the whole autoDevPreviews gate (the user may have started something since the pass
       was queued); a background image needs room in the cache, because from
       DevPreviewPolicy::nearlyFull on, speculative work stops rather than evicting. A
       refusal drops every queued image of that kind -- the next pass rebuilds the list
       from what is still missing -- and goes on with whatever else is queued. */
    {
        const QString next = devPreviewBuildQueue.first();
        QString why;
        bool retry = false;
        QSet<QString> *drop = nullptr;
        if (autoDevPreviewPaths.contains(next) && !autoDevPreviewGate(&why, &retry))
            drop = &autoDevPreviewPaths;
        else if (devPreviewBackgroundPaths.contains(next) && adviseDevPreviewCacheFull()) {
            why = "cache nearly full";
            drop = &devPreviewBackgroundPaths;
        }
        if (drop) {
            const bool wasAuto = (drop == &autoDevPreviewPaths);
            int n = 0;
            for (const QString &p : std::as_const(*drop)) n += devPreviewBuildQueue.removeAll(p);
            drop->clear();
            devPreviewBuildTotal = qMax(devPreviewBuildDone, devPreviewBuildTotal - n);
            if (G::isLogger)
                G::log("MW::devPreviewBuildNext", QString("%1 %2 dropped: %3")
                           .arg(n).arg(wasAuto ? "auto" : "background", why));
            if (wasAuto && retry && G::autoDevPreviews && autoDevPreviewTimer)
                autoDevPreviewTimer->start(qMax(DevPreviewPolicy::kAutoDelayMs,
                                                autoDevPreviewBackoffMs));
            if (devPreviewBuildQueue.isEmpty()) devPreviewBuildFinish();
            else devPreviewBuildNext();
            return;
        }
    }

    devPreviewBuildCurrent = devPreviewBuildQueue.takeFirst();
    devPreviewBuildSyncPaths.remove(devPreviewBuildCurrent);
    devPreviewBackgroundPaths.remove(devPreviewBuildCurrent);
    const QString fPath = devPreviewBuildCurrent;
    /* An auto step carries a cancel token: input or the performance watch stops it at
       the decode's next tile (autoDevPreviewWatchTick, interruptAutoDevPreviews). */
    std::shared_ptr<std::atomic<bool>> cancel;
    if (autoDevPreviewPaths.remove(fPath)) {
        cancel = std::make_shared<std::atomic<bool>>(false);
        autoDevPreviewCancel = cancel;
        autoDevPreviewCancelWhy.clear();
        autoDevPreviewCurrent = fPath;
        autoDevPreviewBusyTicks = 0;
        autoDevPreviewStepClock.start();
        autoDevPreviewWatchClock.start();
        if (autoDevPreviewWatch) autoDevPreviewWatch->start();
        if (G::isPerfProbe)
            qDebug().noquote() << "[AutoDevPreview] start" << QFileInfo(fPath).fileName();
    }
    /* The key this render is ABOUT to depict, captured before it starts. devPreviewStore
       re-derives it on the way out and writes only if the two agree, so an edit made while
       the image rendered cannot stamp the pre-edit pixels with the post-edit key. */
    const QString expectKey = devPreviewBuildKey(fPath);

    updateDevPreviewBuildProgress();

    /* 8-bit sRGB: a devPreview is a JPEG for the screen, not an export master. */
    /* An Auto-settings batch image (its decoded base held for this render): render it
       REDUCED, unless the size preference is already that small. See
       kAutoBatchPreviewEdge and DevPreviewCache "REDUCED". */
    const int cap = G::devPreviewMaxEdge;
    const bool reduced = fPath == presetAutoThumbPath &&
                         (cap == G::kDevPreviewSizeFull || cap > kAutoBatchPreviewEdge);
    /* AN UNEDITED RAW NEEDS THE SENSOR. Its devPreview is the default render, and the
       only reason to build one is that it is better than the camera's embedded JPEG.
       When the sensor decode fails, decodeIndependent falls back to that same JPEG, and
       a default render of it was stored as a "full" devPreview at the embedded size: a
       NIKON D100 NEF (which Winnow cannot sensor-decode) got a 375x570 devPreview, a
       green badge, and a loupe swap to the very picture it already showed. requireSensor
       turns that into a failure instead; devPreviewNoSensor then keeps the speculative
       builds from retrying it on every pause (devPreviewWanted). An EDITED raw keeps the
       fallback: Develop edits it on the same preview, so that is the picture it has. */
    bool needSensor = false;
    if (dm) {
        const int row = dm->rowFromKey(fPath);
        const QString ext = QFileInfo(VersionKey::sourceOf(fPath)).suffix().toLower();
        needSensor = row >= 0 && !dm->index(row, G::DevelopColumn).data().toBool()
                     && RawFormat::HasSensorDecoder(ext);
    }
    developPixelSource(fPath, /*want16Bit*/false, OutputTransform::Space::sRGB,
        [this, fPath, expectKey, reduced, cancel, needSensor](bool ok, const QImage &out) {
            /* A cancelled auto step: nothing to store and nothing to warn about. */
            if (cancel && cancel->load()) {
                autoDevPreviewStepEnded(fPath, /*cancelled*/true);
                devPreviewBuildStepDone();
                return;
            }
            /*  devPreviewStore OWNS THE ADVANCE now. It encodes on a pool thread, so it
                returns long before the step is finished and the counters cannot be
                bumped here -- doing so would start the next render while this one was
                still encoding, which is the one thing the queue exists to prevent. */
            if (ok && !out.isNull()) devPreviewStore(fPath, out, expectKey, reduced);
            else {
                // the render's own failure is logged where it happened
                if (needSensor) devPreviewNoSensor.insert(fPath);
                G::issueDedup("Warning", needSensor
                                  ? "Develop preview not built: the raw sensor decode "
                                    "failed, so it would only repeat the embedded preview"
                                  : "Develop preview not built: the render failed",
                              "MW::devPreviewBuildNext", -1, fPath);
                devPreviewBuildStepDone();
            }
        }, nullptr, -1, /*requireSensor*/needSensor, reduced ? kAutoBatchPreviewEdge : 0,
        /*reportTime*/false, cancel);
}

void MW::requestReducedDevPreviewRebuild()
{
/*
    The second half of the Auto-settings batch's REDUCED previews (kAutoBatchPreviewEdge).
    The batch writes them small to stay fast; without this, only opening the image in
    Develop, the background build or Develop > Developed Previews > Build replaced them,
    so with the background build off a Full-size preference got 2560 px previews for good
    -- and Browse zoomed and showed them at that size.

    Waits for the batch to end (presetAutoProgress total 0): queued earlier, each rebuild
    would sit in front of the batch's own renders on the builder's one thread. A reduced
    store landing after the end (the last image's render) comes straight through. Routed
    as src "reduced", which startDevPreviewBuild defers while Develop is open -- the
    builder only takes the batch's own targets there -- and builds on the way out. The
    cache check in buildDevPreviews skips any image that has been upgraded meanwhile.
*/
    if (presetAutoBatchActive || devPreviewReducedPending.isEmpty()) return;
    const QStringList paths(devPreviewReducedPending.cbegin(),
                            devPreviewReducedPending.cend());
    devPreviewReducedPending.clear();
    if (G::isLogger)
        G::log("MW::requestReducedDevPreviewRebuild", QString::number(paths.count()));
    buildDevPreviews(paths, "reduced");
}

void MW::devPreviewBuildStepDone()
{
/*
    One image is finished with -- written, dropped, or never rendered -- so count it and
    start the next. The single place the build advances.
*/
    ++devPreviewBuildDone;
    const QString finished = devPreviewBuildCurrent;
    devPreviewBuildCurrent.clear();
    // an auto step that completed (a cancelled one has already said so)
    if (!finished.isEmpty() && finished == autoDevPreviewCurrent)
        autoDevPreviewStepEnded(finished, /*cancelled*/false);
    /* An Auto-settings batch image whose decoded base was held for THIS render (see
       developPresetAutoSolve): drop it and let the batch's next solve start. Before
       devPreviewBuildNext, so the solve is queued ahead of the builder's next render. */
    if (!finished.isEmpty() && finished == presetAutoThumbPath)
        releasePresetAutoThumb();
    /* A held thumbnail whose render ended without a store (dropped by a key check,
       failed): clear it the old way. A stored one was already replaced. */
    releaseHeldDevelopIcons();
    devPreviewBuildNext();
}

namespace {
/*  What the pool thread produces. QImage as well as the bytes: the caller needs the
    scaled thumbnail itself to hand to devPreviewUpdated, and rescaling it on the GUI
    thread to get it back would put part of the cost straight back where it was. */
struct DevPreviewEncoded
{
    QByteArray thumbJpg;
    QByteArray previewJpg;
    QImage thumb;
};
}  // namespace

void MW::devPreviewStore(const QString &fPath, const QImage &full,
                         const QString &expectKey, bool reduced)
{
/*
    Write the freshly rendered full-resolution image to the preview cache, and -- for an
    EDITED image only -- the 256px thumbnail into its XMP sidecar.

    THE SCALE AND THE ENCODE RUN ON A POOL THREAD. They used to run here, on the GUI
    thread, and with devPreviewMaxEdge at its default (no cap) that is a full-sensor JPEG
    encode: measured at 283 ms per image on a 60 MP ARW, 832 of 852 main-thread samples
    inside jpeg_write_scanlines. The build renders one image at a time and starts the next
    immediately, so with the background preference on it repeated every ~1.4 s for as long
    as the folder stayed open -- a 20% duty cycle on the GUI thread, which is what a person
    holding the arrow key felt as "a short pause every 35 images". Nothing in either step
    touches a widget or the model: they are pixels in, bytes out.

    WHAT STAYS HERE. Reading the recipe (developBlobFor) reads the Develop dock, and the
    writes that follow touch the model and the views, so those keep the GUI thread. The
    sidecar and cache writes stay too -- they are small and only the edited tier writes a
    sidecar at all, and the sample put neither of them above the noise.

    THE KEY IS CHECKED TWICE, and the second check is the price of going asynchronous. It
    was already re-derived here because a render takes seconds and the user may have edited
    the image, or switched raw engine, meanwhile; the encode adds a few hundred milliseconds
    more of that same window, so it is re-derived again on the way back in. On a mismatch
    the write is skipped and the image simply misses again -- it will be rebuilt, correctly,
    next time.

    NO SIDECAR FOR AN UNEDITED RAW. Its preview is the default render, which the user never
    asked for by editing anything, so creating an XMP file beside it would be writing to their
    library as a side effect of a cache fill. The grid keeps the camera-embedded thumbnail --
    already read during the metadata pass, and just as fast. Only the large tier is cached,
    which is the tier that saves the demosaic.

    EVERY PATH OUT CALLS devPreviewBuildStepDone, including the early returns. It is the
    only thing that advances the build now (see devPreviewBuildNext).
*/
    if (G::isLogger) G::log("MW::devPreviewStore");
    if (!developProperties) { devPreviewBuildStepDone(); return; }

    const QString key = devPreviewBuildKey(fPath);
    if (key.isEmpty() || key != expectKey) {    // moved under us; drop this render
        devPreviewBuildStepDone();
        return;
    }

    /* Which TIER this render belongs to, decided from the recipe itself rather than from
       how devPreviewBuildKey happened to answer. A non-empty recipe whose hash is not the
       key we are about to write under means the two disagree -- the develop badge and the
       stack cache are out of step -- and writing either tier would record a picture under a
       description it does not match. Drop it; the next pass rebuilds from a settled state. */
    const QString blob = developProperties->developBlobFor(fPath);
    const QString recipeKey = Metadata::devPreviewKey(blob, fPath);   // empty when blob is empty
    if (!recipeKey.isEmpty() && recipeKey != key) {
        devPreviewBuildStepDone();
        return;
    }
    const bool edited = !recipeKey.isEmpty();

    /*  Read on the GUI thread and captured by value: these are preferences the user can
        change from a dialog while the encode is in flight. */
    const int cap = G::devPreviewMaxEdge;
    const int quality = G::devPreviewQuality;
    const int iconEdge = G::maxIconSize;

    auto *watcher = new QFutureWatcher<DevPreviewEncoded>(this);
    connect(watcher, &QFutureWatcher<DevPreviewEncoded>::finished, this,
            [this, watcher, fPath, key, blob, edited, expectKey, reduced]
    {
        watcher->deleteLater();
        const DevPreviewEncoded r = watcher->result();

        /*  The second key check. Between dispatching the encode and arriving here the user
            may have edited this image, and writing now would stamp the pre-edit pixels with
            a key that no longer describes them. */
        if (devPreviewBuildKey(fPath) != expectKey) { devPreviewBuildStepDone(); return; }
        if (devPreviewBuildCancelled) { devPreviewBuildStepDone(); return; }
        if (r.thumbJpg.isEmpty() && r.previewJpg.isEmpty()) {
            G::issueDedup("Warning", "Develop preview not built: the JPEG encode failed",
                          "MW::devPreviewStore", -1, fPath);
            devPreviewBuildStepDone();
            return;
        }

        /* Sidecar first: writeDevelopSidecar writes the recipe, the thumbnail and the key in
           ONE pass, so the three can never disagree. The recipe is passed through
           unchanged -- this is not a recipe edit. */
        /* Not for an unedited version: its record keeps a thumbnail only beside a recipe,
           so the write would rewrite the sidecar to store nothing. */
        /* Nor for a stack that was REPAIRED on load: blob is the repaired recipe, and
           writing it would drop the user's masks from disk on a background pass. */
        if (!r.thumbJpg.isEmpty() && (edited || !VersionKey::isVersion(fPath))
            && developProperties->sidecarRecipeRewritable(fPath)) {
            Metadata::writeDevelopSidecar(fPath, blob, r.thumbJpg.toBase64());
            // an edited image is restamped by devPreviewUpdated below
            if (!edited) restampCatalogAfterOwnWrite(fPath);
        }
        if (!r.previewJpg.isEmpty()) {
            DevPreviewCache::instance().put(fPath, key.toLatin1(), r.previewJpg, reduced);
            slideShowDevPreviewBuilt(fPath);    // a random slide decoded ahead: redo it
            /* A stand-in: rebuild it at the preference's size when the batch is over. */
            if (reduced) {
                devPreviewReducedPending.insert(fPath);
                requestReducedDevPreviewRebuild();
            }
        }

        if (edited) {
            /* Bring the grid (and the image cache) into line, exactly as a flushed edit does. */
            devPreviewUpdated(fPath, r.thumbJpg.isEmpty() ? QImage() : r.thumb);
            /* The image ON SCREEN outside Develop is showing a decode that lacks this
               recipe -- no current devPreview existed, which is why it was built (e.g.
               Develop was left with the crop tool open). Re-cache it so the loupe swaps
               to the developed preview now instead of on the next visit. */
            if (!r.previewJpg.isEmpty() && imageCache && dm && fPath == dm->currentKey
                && G::operationMode != G::OperationMode::Develop
                && G::previewSource == G::PreviewSource::Developed) {
                imageCache->invalidate({fPath}, "MW::devPreviewStore");
                emit setImageCachePosition(fPath, "MW::devPreviewStore");
            }
            devPreviewBuildStepDone();
            return;
        }

        /* DEFAULT RENDER: devPreviewUpdated would be actively harmful here. It is written for an
           edit, so a null thumbnail means "the icon on screen is now stale" and it clears the
           row, tells MetaRead to re-arm (invalidateLoadedIcons) and calls reloadIconChunk. None
           of that is true of an unedited raw -- its camera thumbnail is correct and unchanged --
           and doing it once per image through a thousand-image build would thrash the grid for
           the whole run.

           The one thing worth doing is dropping the full-size image cached for this path: it was
           decoded from the camera JPEG, and the next visit should serve the devPreview just
           written instead.

           THE IMAGE ON SCREEN swaps now, but only when its embedded preview is too small for
           the loupe (devPreviewWanted: a D100 NEF carries 570 px, a Sony ARW 1616 px). Going
           from a soft upscale to full resolution is the upgrade the user is waiting for, so
           it is worth the change of look. A raw whose camera JPEG is already big enough (a
           menu build renders those too) keeps its loupe picture and picks the preview up on
           the next visit, rather than changing look under the user. Not in Develop, and not
           with Show Edits off (Original), where the loupe would not serve it anyway. */
        if (imageCache && dm && fPath != dm->currentKey) {
            imageCache->invalidate({fPath}, "MW::devPreviewStore default render");
        }
        else if (!r.previewJpg.isEmpty() && imageCache && dm
                 && G::operationMode != G::OperationMode::Develop
                 && G::previewSource == G::PreviewSource::Developed
                 && devPreviewWanted(fPath)) {
            imageCache->invalidate({fPath}, "MW::devPreviewStore default render, on screen");
            emit setImageCachePosition(fPath, "MW::devPreviewStore");
        }
        devPreviewBuildStepDone();
    });

    /*  THE POOL THREAD. `full` is captured by value, which is a QImage refcount rather than
        a copy of the pixels, and nothing else writes it. */
    watcher->setFuture(QtConcurrent::run([full, edited, cap, quality, iconEdge] {
        auto encode = [](const QImage &im, int q, QByteArray &out) {
            QBuffer buf(&out);
            if (!buf.open(QIODevice::WriteOnly)) return false;
            return im.save(&buf, "JPG", q);
        };

        DevPreviewEncoded r;

        /* Thumbnail tier: a 256 px grid icon in the sidecar, fixed at 85. It is deliberately
           NOT governed by the "Developed preview quality" preference -- that setting is about
           what the loupe shows at 100%, and a few KB of icon is not where disk is spent. */
        if (edited) {
            r.thumb = full.scaled(iconEdge, iconEdge,
                                  Qt::KeepAspectRatio, Qt::SmoothTransformation);
            if (!encode(r.thumb, 85, r.thumbJpg)) r.thumbJpg.clear();
        }

        QImage preview = full;
        if (cap > 0 && qMax(preview.width(), preview.height()) > cap)
            preview = preview.scaled(cap, cap, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (!encode(preview, quality, r.previewJpg)) r.previewJpg.clear();

        return r;
    }));
}

void MW::dropQueuedDevPreviews(const QSet<QString> &paths)
{
/*
    Withdraw queued builds that are no longer wanted -- a slideshow's look-ahead for
    slides it has already shown (MW::slideShowBuildAhead). Never the render in flight,
    and never a multi-image edit target (a "sync" path), whose thumbnail waits on it.
*/
    if (paths.isEmpty() || devPreviewBuildQueue.isEmpty()) return;
    int n = 0;
    for (const QString &p : paths) {
        if (devPreviewBuildSyncPaths.contains(p)) continue;
        n += devPreviewBuildQueue.removeAll(p);
    }
    if (n == 0) return;
    if (G::isLogger) G::log("MW::dropQueuedDevPreviews", QString::number(n));
    devPreviewBuildTotal = qMax(devPreviewBuildDone, devPreviewBuildTotal - n);
    if (devPreviewBuildQueue.isEmpty() && devPreviewBuildCurrent.isEmpty()
        && devPreviewBuildTotal > 0) {
        devPreviewBuildFinish();
        return;
    }
    updateDevPreviewBuildProgress();
}

void MW::updateDevPreviewBuildProgress()
{
/*
    Paint the status-bar row. devPreviewBuildDone is the count COMPLETED, which is also
    the 0-based index of the image now rendering, so the bar includes the one in flight --
    the same reading as the other sequential rows (Raw Denoise, Demosaicing).
*/
    if (!devPreviewBuildTotal || !progress || devPreviewBuildQuiet) return;
    progress->updateProgress(progressDevPreviewRow, devPreviewBuildDone,
                             devPreviewBuildTotal);
}

void MW::devPreviewBuildFinish(const QString &reason)
{
/*
    End the run, whether it completed, was cancelled or was pre-empted by Develop mode.
    Anything still queued is DISCARDED rather than remembered: the queue is rebuilt from
    what is actually missing whenever the command runs again, so a stale queue could only
    be wrong.
*/
    if (G::isLogger) G::log("MW::devPreviewBuildFinish", reason);

    const int done = devPreviewBuildDone;
    const bool wasRunning = devPreviewBuildTotal > 0;

    /* The run is ending with the Auto batch's held image still queued or in flight:
       its render will not come, so do not hold the batch for it. */
    if (!presetAutoThumbPath.isEmpty() &&
        (devPreviewBuildQueue.contains(presetAutoThumbPath) ||
         devPreviewBuildCurrent == presetAutoThumbPath))
        releasePresetAutoThumb();

    devPreviewBuildQueue.clear();
    devPreviewBuildCurrent.clear();
    devPreviewBuildSyncPaths.clear();
    autoDevPreviewPaths.clear();
    devPreviewBackgroundPaths.clear();
    devPreviewBuildQuiet = false;
    /* An auto render still in flight belongs to the run being ended: cancel it, so its
       callback takes the cancelled path, and free the pass so the next tick can start. */
    if (!autoDevPreviewCurrent.isEmpty()) {
        if (autoDevPreviewCancel) autoDevPreviewCancel->store(true);
        autoDevPreviewCurrent.clear();
        if (autoDevPreviewWatch) autoDevPreviewWatch->stop();
    }
    releaseHeldDevelopIcons();          // nothing queued is coming now
    devPreviewBuildTotal = 0;
    devPreviewBuildDone = 0;
    devPreviewBuildCancelled = false;

    const bool fromMenu = devPreviewBuildFromMenu;
    devPreviewBuildFromMenu = false;

    /* Clear the bar and hide the row. Done unconditionally: a run that never started
       still leaves nothing behind, and clearProgress on an already-hidden row is a
       no-op. */
    if (progress) progress->clearProgress(progressDevPreviewRow);

    if (!wasRunning) return;

    /* Only a run the user asked for reports. A background build is meant to be
       unnoticed -- the row said it was happening and the grid shows the result. */
    if (!fromMenu || !G::popup) return;
    if (!reason.isEmpty())
        G::popup->showPopup(QString("Developed previews: %1 built, %2.")
                                .arg(done).arg(reason), 3000);
    else if (done > 0)
        G::popup->showPopup(QString("Built %1 developed preview%2.")
                                .arg(done).arg(done == 1 ? "" : "s"), 2000);
}

void MW::cancelDevPreviewBuild()
{
/*
    Stop after the render in flight returns. The render itself is not abortable -- it is
    inside developCompositeStack on a worker -- so the flag is read by devPreviewBuildNext
    when that render calls back.
*/
    if (G::isLogger) G::log("MW::cancelDevPreviewBuild");
    if (devPreviewBuildTotal == 0) return;
    devPreviewBuildCancelled = true;
}

QStringList MW::visibleThumbnailKeys()
{
/*
    The row keys of the thumbnails on screen now: the union of what the grid, the
    filmstrip and the table each show (in Table mode the filmstrip and the table scroll
    independently, so their pages can be far apart), in proxy order, without repeats.

    An icon view's range is capped at one page. Its updateVisible can report a range
    running to the end of the model (no cell under its top-left probe), and on an
    unfiltered Library that would be every image in the catalog -- the very scope this
    exists to avoid.
*/
    QSet<int> rows;
    const int count = dm ? dm->sf->rowCount() : 0;
    auto add = [&](int first, int last, int cap) {
        if (first < 0 || last < first) return;
        last = qMin(qMin(last, first + cap - 1), count - 1);
        for (int r = first; r <= last; ++r) rows.insert(r);
    };
    auto addIcons = [&](IconView *v) {
        if (!v || !v->isVisible()) return;
        v->updateVisible("MW::visibleThumbnailKeys");
        add(v->firstVisibleCell, v->lastVisibleCell,
            qMax(1, v->cellsPerPageRow) * (v->rowsPerPage + 2));
    };
    addIcons(gridView);
    addIcons(thumbView);
    if (tableView && tableView->isVisible()) {
        tableView->updateVisible("MW::visibleThumbnailKeys");
        const int rowH = qMax(1, tableView->verticalHeader()->defaultSectionSize());
        add(tableView->firstVisibleRow, tableView->lastVisibleRow,
            tableView->viewport()->height() / rowH + 2);
    }

    QList<int> sorted(rows.cbegin(), rows.cend());
    std::sort(sorted.begin(), sorted.end());
    QStringList keys;
    keys.reserve(sorted.size());
    for (int r : std::as_const(sorted))
        keys << dm->sf->index(r, 0).data(G::KeyRole).toString();
    return keys;
}

void MW::buildDevPreviewsForSelection()
{
/*
    Develop > Developed Previews > Build. Acts on the selection when it holds two or more
    images, otherwise on the thumbnails on screen (visibleThumbnailKeys).

    NOT THE WHOLE VIEW. That was the fallback until 2026-11-27, and in an unfiltered
    Library it queued every raw in the catalog (tens of thousands): hours of
    renders, more than the cache holds, and minutes of silent "is it already built?"
    checks before the progress row even appeared. What is on screen is what the user is
    looking at, and scrolling on and asking again extends it. The background build
    preference still covers a whole folder.
*/
    if (G::isLogger) G::log("MW::buildDevPreviewsForSelection");
    if (!dm || dm->rowCount() == 0) return;

    QStringList paths;
    const QModelIndexList sel = RowSelection::Rows(dm->selectionModel);
    if (sel.count() > 1) {
        for (const QModelIndex &idx : sel)
            paths << idx.data(G::KeyRole).toString();
    }
    else paths = visibleThumbnailKeys();
    if (paths.isEmpty()) {
        if (G::popup) G::popup->showPopup("No thumbnails are showing.", 2000);
        return;
    }
    buildDevPreviews(paths, "menu");
}

void MW::buildEditedDevPreviews()
{
/*
    Develop > Developed Previews > Build (Edited Only). The selection when it holds two
    or more images, otherwise every row in the view, keeping only images with a develop
    recipe. Unedited raws, which the other command also renders, are left alone.
    WIDER than buildDevPreviewsForSelection, whose fallback is the thumbnails on screen:
    edited images are a small population, so the whole view is affordable here.
*/
    if (G::isLogger) G::log("MW::buildEditedDevPreviews");
    buildEditedDevPreviewsIn(true);
}

void MW::buildEditedDevPreviewsFiltered()
{
/*
    Thumbnail context menu > Build Edited Previews (Filtered). Every edited row in the
    view, whatever is selected. A right-click usually selects the image under the cursor,
    so honouring the selection would make the command depend on where the user happened
    to click.
*/
    if (G::isLogger) G::log("MW::buildEditedDevPreviewsFiltered");
    buildEditedDevPreviewsIn(false);
}

void MW::buildEditedDevPreviewsIn(bool honourSelection)
{
/*
    Queue the edited images in scope: the selection when honourSelection and it holds two
    or more images, otherwise every row in the view.

    "The view" is the proxy, so the current filter limits it: a filtered Library builds
    for the edited images it shows, not for every edit in the catalog. G::DevelopColumn
    came from the sidecar during the metadata read, so no file is opened to decide.
*/
    if (!dm || dm->rowCount() == 0) return;

    auto isEdited = [](const QModelIndex &sfIdx) {
        return sfIdx.sibling(sfIdx.row(), G::DevelopColumn).data().toBool();
    };

    QStringList paths;
    QModelIndexList sel;
    if (honourSelection) sel = RowSelection::Rows(dm->selectionModel);
    if (sel.count() > 1) {
        for (const QModelIndex &idx : sel)
            if (isEdited(idx)) paths << idx.data(G::KeyRole).toString();
    }
    else {
        for (int row = 0; row < dm->sf->rowCount(); ++row) {
            const QModelIndex idx = dm->sf->index(row, 0);
            if (isEdited(idx)) paths << idx.data(G::KeyRole).toString();
        }
    }
    if (paths.isEmpty()) {
        if (G::popup) G::popup->showPopup(sel.count() > 1
                                              ? "No edited images are selected."
                                              : "No edited images are showing.", 2000);
        return;
    }
    buildDevPreviews(paths, "menu");
}

void MW::queueBackgroundDevPreviewBuild()
{
/*
    Called once per folder load when the preference is on. Queues two populations:

      o every EDITED image with no current preview -- the original purpose. Cheap to find
        (G::DevelopColumn came from the sidecar during the metadata read) and usually a
        handful of images.
      o every RAW whose embedded preview is too small for the loupe (devPreviewWanted,
        DevPreviewPolicy::smallPreviewRaw), so its DEFAULT RENDER is cached. Until
        2026-11-28 this was every raw with a sensor decoder; a raw with a good embedded
        preview already browses at JPEG speed, so building it only changed the look and
        spent the cache. The rule is shared with autoDevPreviews.

    The second is a different order of magnitude: a thousand-raw folder is a thousand full
    sensor decodes and composites, run strictly one at a time, so hours rather than seconds.
    That is the deliberate trade -- a long one-off cost for a folder that browses like JPEGs
    afterwards. It is why the work stays off the GUI thread, yields to Develop mode, and is
    abandoned wholesale when the user leaves the folder (MW::stop -> cancelDevPreviewBuild).

    Rows already holding a current preview are filtered out downstream by buildDevPreviews
    (off the GUI thread), so re-opening a folder that finished building queues nothing.

    ONLY WHERE THE USER SAID THEIR LIBRARY IS. A devPreview is keyed on the image's PATH
    and stored outside the image, so building one for a folder the user is passing through
    is work thrown away. The case that makes this a bug rather than an inefficiency is a
    camera card: selecting one would queue a full sensor decode of every raw on it -- hours
    -- and then ingest copies those files to a different path and the card is erased, so
    every preview built is orphaned at the moment it could first have been used, having
    evicted real library entries from the LRU cap on the way out. A network share is the
    same read cost without the orphaning.

    THE SCOPE TABLE ALREADY ANSWERS THIS. The rule is DevPreviewPolicy::folderEligible
    (Main/devpreviewpolicy.h -- its own header so it can be tested without a MainWindow),
    and with a scope table it reduces to the same test isCatalogScopeFolder makes: "the
    user nominated this folder for cataloguing", which is the same statement as "this is
    part of my library". It is a PREFIX test -- a subfolder created five minutes ago under
    a recursive include row is in scope immediately, with no catalog scan needed first,
    which is why SCOPE MEMBERSHIP is tested rather than whether the catalog already holds
    rows for the folder. A card is never under it.

    WITH NO SCOPE TABLE AT ALL the question has not been asked yet (promptForCatalogScope
    asks it once and can be dismissed), so fall back to the volume itself: build on fixed
    local drives, skip removable and network. That keeps the preference working out of the
    box without touching a card.

    Neither test applies to Develop > Developed Previews > Build. Asking for it
    explicitly, on a card, means it -- see buildDevPreviewsForSelection.
*/
    if (G::isLogger) G::log("MW::queueBackgroundDevPreviewBuild");
    if (!G::buildDevPreviewsInBackground) return;
    if (!dm || dm->rowCount() == 0) return;
    /* Speculative work stops, never evicts, once the cache is nearly full. */
    if (adviseDevPreviewCacheFull()) return;

    /*  Per FOLDER, not per volume: a recursive load routinely spans folders that are in
        scope and folders that are not. Memoised for this pass only -- a verdict about
        removable media is true only while the media is still mounted. */
    const bool scopeDefined = !catalogScope.isEmpty();
    QHash<QString, bool> eligible;
    auto folderAllowed = [&](const QString &folder) {
        auto it = eligible.find(folder);
        if (it == eligible.end()) {
            const bool ok = DevPreviewPolicy::folderEligible(catalogScope, folder);
            if (!ok && G::isLogger)
                G::log("MW::queueBackgroundDevPreviewBuild", "skipped " + folder + " (" +
                       (scopeDefined ? "not in catalog scope"
                                     : VolumeInfo::kindName(VolumeInfo::kindOf(folder)) +
                                           " volume, no catalog scope defined") + ")");
            it = eligible.insert(folder, ok);
        }
        return it.value();
    };

    QStringList paths;
    for (int row = 0; row < dm->rowCount(); ++row) {
        const QString fPath =
            dm->index(row, G::PathColumn).data(G::KeyRole).toString();
        if (fPath.isEmpty()) continue;
        const QFileInfo info(VersionKey::sourceOf(fPath));     // a version: its file's folder
        /* absoluteDir().path() is the spelling the catalog's folder column uses
           (DataModel::catalogRows), so the two cannot disagree about the same folder. */
        if (!folderAllowed(info.absoluteDir().path())) continue;
        /* Model reads only -- no file is opened here. buildDevPreviews makes the real
           (and more expensive) per-path decision, on a worker thread. */
        if (!devPreviewWanted(fPath)) continue;
        paths << fPath;
    }
    if (paths.isEmpty()) return;
    buildDevPreviews(paths, "background");
}

void MW::clearDevPreviewCache()
{
/*
    Develop > Developed Previews > Clear Cache. Previews are disposable -- every one can
    be re-rendered from the recipe in the image's sidecar -- but a folder of them is
    minutes of rendering, so confirm.

    Only the on-disk tier is cleared. The 256px thumbnails live in the sidecars and are
    the image's own property; deleting those would be an edit to the user's files, not a
    cache operation.
*/
    if (G::isLogger) G::log("MW::clearDevPreviewCache");

    const qint64 bytes = DevPreviewCache::instance().totalBytes();
    const int n = DevPreviewCache::instance().count();
    if (n == 0) {
        if (G::popup) G::popup->showPopup("The developed preview cache is empty.", 2000);
        return;
    }

    const QMessageBox::StandardButton ret = MsgBox::question(
        this, "Clear developed preview cache",
        QString("Delete %1 cached developed previews (%2 GB)?\n\n"
                "Your develop edits are not affected -- they are stored with each image. "
                "Previews are rebuilt as you visit and edit images again.")
            .arg(n).arg(double(bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ret != QMessageBox::Yes) return;

    DevPreviewCache::instance().clear();

    /* The loupe may be showing pixels that came out of the cache. Nothing is stale --
       clearing does not change what an image looks like -- so there is no repaint to do
       beyond letting the next visit re-render. */
    if (G::popup)
        G::popup->showPopup(QString("Cleared %1 developed previews.").arg(n), 2000);
}
