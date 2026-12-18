#include "Main/mainwindow.h"
#include "ImageMerge/hdrmergedlg.h"
#include "ImageMerge/panomergedlg.h"
#include "ImageFormats/Raw/rawformat.h"
#include "Utilities/versionkey.h"
#include "Utilities/fileops.h"

#include <cmath>

/*
    TOOLS > MERGE (notes/Documentation.md "Image Merge"). HDR is built: the dialog
    (ImageMerge/hdrmergedlg.h) collects the choices and closes on Merge; the merge runs on
    HdrMergeJob's thread and reports in the status bar's Merge row; the result joins the
    folder (or the catalog) like an export. Panorama is built the same way
    (ImageMerge/panomergedlg.h, PanoMergeJob), its dialog analyzing the frames and
    previewing the merge before it runs. HDR Panorama is listed, disabled with its
    reason.
*/

bool MW::mergeRunning() const
{
    return (hdrMergeJob && hdrMergeJob->isRunning())
           || (panoMergeJob && panoMergeJob->isRunning());
}

void MW::hdrMergeFromSelection()
{
    if (G::isLogger) G::log("MW::hdrMergeFromSelection");

    if (mergeRunning()) {
        G::popup->showPopup(tr("A merge is already running: its progress is in the "
                               "status bar."), 2500);
        return;
    }

    QStringList selected;
    if (!dm->getSelectionOrPicks(selected)) selected.clear();
    /* A version (virtual copy) is its master's file: the merge reads pixels, not
       recipes. */
    QStringList paths;
    for (const QString &k : std::as_const(selected)) {
        const QString p = VersionKey::sourceOf(k);
        if (!paths.contains(p)) paths << p;
    }
    if (paths.size() < 2) {
        G::popup->showPopup(tr("Select two or more bracketed raw frames to merge."), 2500);
        return;
    }
    QStringList notRaw;
    for (const QString &p : std::as_const(paths))
        if (!RawFormat::HasSensorDecoder(QFileInfo(p).suffix().toLower()))
            notRaw << QFileInfo(p).fileName();
    if (!notRaw.isEmpty()) {
        G::popup->showPopup(tr("An HDR merge reads raw frames, and these are not raw "
                               "files Winnow decodes: %1").arg(notRaw.join(", ")), 4000);
        return;
    }

    /* In capture order, with what the datamodel already knows of each exposure. */
    QList<HdrMergeDlg::Frame> frames;
    QList<QDateTime> when;
    for (const QString &p : std::as_const(paths)) {
        HdrMergeDlg::Frame f;
        f.path = p;
        const int row = dm->rowFromKey(p);
        QDateTime t;
        if (row >= 0) {
            const double shutter = dm->index(row, G::ShutterspeedColumn).data().toDouble();
            const double aperture = dm->index(row, G::ApertureColumn).data().toDouble();
            const int iso = dm->index(row, G::ISOColumn).data().toInt();
            t = dm->index(row, G::CreatedColumn).data().toDateTime();
            QStringList parts;
            if (shutter > 0)
                parts << (shutter < 1.0 ? QString("1/%1 s").arg(qRound(1.0 / shutter))
                                        : QString("%1 s").arg(shutter));
            if (aperture > 0) parts << QString("f/%1").arg(aperture, 0, 'f', 1);
            if (iso > 0) parts << QString("ISO %1").arg(iso);
            f.exposure = parts.join("  ");
            if (shutter > 0) {
                const double n = aperture > 0 ? aperture : 1.0;
                f.ev = std::log2(shutter * (iso > 0 ? iso : 100) / (n * n));
                f.hasEv = true;
            }
        }
        int at = 0;
        while (at < when.size() && t.isValid() && when.at(at).isValid() && when.at(at) <= t)
            ++at;
        if (!t.isValid()) at = int(frames.size());
        frames.insert(at, f);
        when.insert(at, t);
    }
    QStringList ordered;
    for (const HdrMergeDlg::Frame &f : std::as_const(frames)) ordered << f.path;

    /* The last format chosen: "dng" or "jxl". */
    const HdrMergeJob::Format format =
        settings->value("hdrMergeFormat", "dng").toString() == "jxl"
            ? HdrMergeJob::Format::Jxl : HdrMergeJob::Format::Dng;
    HdrMergeDlg dlg(frames, HdrMergeJob::DefaultOutput(ordered, format),
                    settings->value("hdrMergeAlign", true).toBool(), format, this);
    if (dlg.exec() != QDialog::Accepted) return;
    writeSetting("hdrMergeAlign", dlg.align());
    writeSetting("hdrMergeFormat", HdrMergeJob::Extension(dlg.format()));

    if (!hdrMergeJob) {
        hdrMergeJob = new HdrMergeJob(this);
        connect(hdrMergeJob, &HdrMergeJob::stage, this, &MW::onHdrMergeStage,
                Qt::QueuedConnection);
        connect(hdrMergeJob, &HdrMergeJob::finished, this, &MW::onHdrMergeFinished);
    }
    HdrMergeJob::Options o;
    o.paths = ordered;
    o.reference = dlg.reference();
    o.align = dlg.align();
    o.format = dlg.format();
    o.out = dlg.outPath();
    if (!hdrMergeJob->start(o)) return;
    onHdrMergeStage(0, HdrMergeJob::Cells(int(ordered.size())), tr("Starting"));
    enableSelectionDependentMenus();            // HDR... greys while one runs
    G::popup->showPopup(tr("Merging %1 frames: the progress is in the status bar, and "
                           "Esc stops it.").arg(ordered.size()), 2500);
}

void MW::onHdrMergeStage(int cell, int cells, const QString &what)
{
/*
    The status-bar Merge row: a cell per stage (see HdrMergeJob). The label is fixed;
    what is happening is the tooltip, as for the Export row.
*/
    if (!progress || progressMergeRow < 0) return;
    progress->setRowToolTip(progressMergeRow,
                            tr("HDR merge: %1\nEsc to stop").arg(what));
    /* Never a full bar until the file is in the folder: one more cell for that. */
    progress->updateProgress(progressMergeRow, cell, cells + 1);
}

void MW::onHdrMergeFinished(const HdrMergeJob::Result &r)
{
    if (G::isLogger) G::log("MW::onHdrMergeFinished", r.ok ? r.out : r.error);
    if (HdrMergeJob::reportTime)
        for (const QString &line : r.timings) qDebug().noquote() << line;

    auto endRow = [this]() {
        if (!progress || progressMergeRow < 0) return;
        progress->clearProgress(progressMergeRow);
        progress->setRowToolTip(progressMergeRow, QString());
    };
    enableSelectionDependentMenus();

    if (r.aborted) {
        endRow();
        G::popup->showPopup(tr("The HDR merge was stopped: nothing was written."), 2500);
        return;
    }
    if (!r.ok) {
        endRow();
        G::issue("Warning", "HDR merge failed: " + r.error, "MW::onHdrMergeFinished");
        G::popup->showPopup(tr("The HDR merge failed: %1").arg(r.error), 5000);
        return;
    }
    for (const QString &w : r.warnings)
        G::issue("Info", "HDR merge: " + w, "MW::onHdrMergeFinished", -1, r.out);

    QString msg = tr("Merged %1 frames into %2 (%3 s, %4 stops of headroom)")
                      .arg(r.frames).arg(QFileInfo(r.out).fileName())
                      .arg(r.seconds, 0, 'f', 1).arg(r.headroomStops, 0, 'f', 1);
    if (r.aligned > 0)
        msg += tr("\n%1 frame%2 aligned to the reference")
                   .arg(r.aligned).arg(r.aligned == 1 ? "" : "s");
    if (!r.warnings.isEmpty()) msg += "\n" + r.warnings.join("\n");

    mergeJoined(r.out, msg);
}

void MW::mergeJoined(const QString &out, const QString &msg)
{
    auto endRow = [this]() {
        if (!progress || progressMergeRow < 0) return;
        progress->clearProgress(progressMergeRow);
        progress->setRowToolTip(progressMergeRow, QString());
    };
    /* The new file joins what is loaded, as an export does (MW::onExportFinished): the
       catalog decides in the Library, the folder view elsewhere. */
    FileOps::onCreated({out});
    if (progress && progressMergeRow >= 0)
        progress->setRowToolTip(progressMergeRow,
                                G::scope == G::Scope::Catalog
                                    ? tr("Merged: updating the catalog")
                                    : tr("Merged: updating the folder view"));
    if (G::scope == G::Scope::Catalog) {
        catalogCreatedPending << out;
        catalogCreatedFilesThen([this, endRow, msg]() {
            fsTree->updateCount();
            bookmarks->updateCount();
            endRow();
            G::popup->showPopup(msg, 4000);
        });
        return;
    }
    const QString folder = QFileInfo(out).absolutePath();
    if (dm && dm->isFolderLoaded(folder)) insertFiles({out});
    fsTree->updateCount();
    bookmarks->updateCount();
    endRow();
    G::popup->showPopup(msg, 4000);
}

void MW::panoMergeFromSelection()
{
    if (G::isLogger) G::log("MW::panoMergeFromSelection");

    if (mergeRunning()) {
        G::popup->showPopup(tr("A merge is already running: its progress is in the "
                               "status bar."), 2500);
        return;
    }
    QStringList selected;
    if (!dm->getSelectionOrPicks(selected)) selected.clear();
    /* A version (virtual copy) is its master's file: the merge reads pixels. */
    QStringList paths;
    for (const QString &k : std::as_const(selected)) {
        const QString p = VersionKey::sourceOf(k);
        if (!paths.contains(p)) paths << p;
    }
    if (paths.size() < 2) {
        G::popup->showPopup(tr("Select two or more overlapping frames to merge."), 2500);
        return;
    }
    /* Raw files, or JPEG / TIFF / PNG / JPEG XL files: one kind, not a mix. */
    QStringList unreadable, raws, rendered;
    for (const QString &p : std::as_const(paths)) {
        const QString ext = QFileInfo(p).suffix().toLower();
        if (RawFormat::HasSensorDecoder(ext)) raws << QFileInfo(p).fileName();
        else if (PanoMerge::ReadsRendered(ext)) rendered << QFileInfo(p).fileName();
        else unreadable << QFileInfo(p).fileName();
    }
    if (!unreadable.isEmpty()) {
        G::popup->showPopup(tr("A panorama merge reads raw files Winnow decodes, or JPEG, "
                               "TIFF, PNG and JPEG XL files. These are neither: %1")
                                .arg(unreadable.join(", ")), 4000);
        return;
    }
    if (!raws.isEmpty() && !rendered.isEmpty()) {
        G::popup->showPopup(tr("The selection mixes raw files (%1) with other files (%2): "
                               "a panorama merges one kind at a time.")
                                .arg(raws.first()).arg(rendered.first()), 4000);
        return;
    }
    /* Each kind remembers its own format: JPEGs cannot be written as a DNG, and merging
       some must not turn the raws' choice into a TIFF. */
    const QString formatKey = raws.isEmpty() ? "panoMergeFormatRendered" : "panoMergeFormat";
    const QString formatDefault = raws.isEmpty() ? "tif" : "dng";
    /* In capture order: the frame in the middle of the sweep describes the DNG. */
    std::stable_sort(paths.begin(), paths.end(), [this](const QString &a, const QString &b) {
        const int ra = dm->rowFromKey(a), rb = dm->rowFromKey(b);
        const QDateTime ta = ra >= 0 ? dm->index(ra, G::CreatedColumn).data().toDateTime()
                                     : QDateTime();
        const QDateTime tb = rb >= 0 ? dm->index(rb, G::CreatedColumn).data().toDateTime()
                                     : QDateTime();
        return ta.isValid() && tb.isValid() && ta < tb;
    });

    PanoMerge::Settings st;
    st.projection = settings->value("panoMergeProjection", -1).toInt();
    st.boundaryWarp = settings->value("panoMergeBoundaryWarp", 0).toInt();
    st.format = settings->value(formatKey, formatDefault).toString();
    st.autoCrop = settings->value("panoMergeAutoCrop", true).toBool();
    st.fillEdges = settings->value("panoMergeFillEdges", false).toBool();
    st.autoSettings = settings->value("panoMergeAutoSettings", false).toBool();
    PanoMergeDlg dlg(paths, PanoMergeJob::DefaultOutput(paths, st.format), st, this);
    if (dlg.exec() != QDialog::Accepted) return;
    st = dlg.settings();
    writeSetting("panoMergeProjection", st.projection);
    writeSetting("panoMergeBoundaryWarp", st.boundaryWarp);
    writeSetting(formatKey, st.format);
    writeSetting("panoMergeAutoCrop", st.autoCrop);
    writeSetting("panoMergeFillEdges", st.fillEdges);
    writeSetting("panoMergeAutoSettings", st.autoSettings);

    if (!panoMergeJob) {
        panoMergeJob = new PanoMergeJob(this);
        connect(panoMergeJob, &PanoMergeJob::stage, this, &MW::onPanoMergeStage,
                Qt::QueuedConnection);
        connect(panoMergeJob, &PanoMergeJob::finished, this, &MW::onPanoMergeFinished);
    }
    PanoMergeJob::Options o;
    o.paths = paths;
    o.model = dlg.model();
    o.settings = st;
    o.out = dlg.outPath();
    if (!panoMergeJob->start(o)) return;
    onPanoMergeStage(0, PanoMergeJob::kCells, tr("Starting"));
    enableSelectionDependentMenus();
    G::popup->showPopup(tr("Merging the panorama: the progress is in the status bar, and "
                           "Esc stops it."), 2500);
}

void MW::onPanoMergeStage(int cell, int cells, const QString &what)
{
    if (!progress || progressMergeRow < 0) return;
    progress->setRowToolTip(progressMergeRow, tr("Panorama merge: %1\nEsc to stop").arg(what));
    progress->updateProgress(progressMergeRow, cell, cells + 1);
}

void MW::onPanoMergeFinished(const PanoMergeJob::Result &r)
{
    if (G::isLogger) G::log("MW::onPanoMergeFinished", r.ok ? r.out : r.error);
    if (PanoMergeJob::reportTime)
        for (const QString &line : r.timings) qDebug().noquote() << line;
    enableSelectionDependentMenus();
    auto endRow = [this]() {
        if (!progress || progressMergeRow < 0) return;
        progress->clearProgress(progressMergeRow);
        progress->setRowToolTip(progressMergeRow, QString());
    };
    if (r.aborted) {
        endRow();
        G::popup->showPopup(tr("The panorama merge was stopped: nothing was written."), 2500);
        return;
    }
    if (!r.ok) {
        endRow();
        G::issue("Warning", "Panorama merge failed: " + r.error, "MW::onPanoMergeFinished");
        G::popup->showPopup(tr("The panorama merge failed: %1").arg(r.error), 5000);
        return;
    }
    for (const QString &w : r.warnings)
        G::issue("Info", "Panorama merge: " + w, "MW::onPanoMergeFinished", -1, r.out);
    /* The recipe before the file joins: its crop, Auto Settings and lens correction off
       are there when the panorama is first shown. */
    if (!r.recipe.isEmpty()) Metadata::writeDevelopSidecar(r.out, r.recipe, QString());

    QString msg = tr("Merged %1 of %2 frames into %3 (%4, %5 x %6 px, %7 s)")
                      .arg(r.used).arg(r.frames).arg(QFileInfo(r.out).fileName())
                      .arg(r.projection).arg(r.width).arg(r.height)
                      .arg(r.seconds, 0, 'f', 1);
    if (!r.warnings.isEmpty()) msg += "\n" + r.warnings.join("\n");
    mergeJoined(r.out, msg);
}
