#include "Main/mainwindow.h"
#include "Main/guardedjob.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layermatch.h"
#include "Develop/Layers/layertool.h"
#include "Utilities/clipboardimage.h"
#include "Utilities/versionkey.h"
#include <QColorSpace>
#include <QImageReader>

/*
    PIXEL LAYERS: WHAT TAKES A FILE, A RENDER OR A THREAD ("Layers in Develop" in
    notes/Documentation.md). The recipe is DevelopProperties' (developlayers.cpp), the
    gestures LayerTool's; this is pasting, placing, reading, baking and cleaning up.

    ONE WORKER (layerPool, one thread), so its jobs run in the order they were asked for.
    That is also what makes the clean-up safe: it is asked for with a list of what is in
    use, and a paste asked for later stores its pixels after the clean-up has run, never
    in the middle of it.
*/

static bool developMode()
{
    return G::operationMode == G::OperationMode::Develop;
}

void MW::createLayerPool()
{
    layerPool = new QThreadPool(this);
    layerPool->setMaxThreadCount(1);
    layerPool->setStackSize(8 * 1024 * 1024);       // the feature search is deep
}

QSizeF MW::layerFrameSize()
{
/*
    The photo's full size, oriented and uncropped: the pixels a layer's X, Y and scale are
    counted in. Remembered for the image, because the working image it is read from can be
    evicted while the panel still needs it. Empty until the photo has been decoded.
*/
    const QString fPath = dm ? dm->currentKey : QString();
    if (fPath.isEmpty()) return QSizeF();
    const QSize now = layerPhotoSize(fPath);
    if (!now.isEmpty()) {
        layerFrameOf = fPath;
        layerFrame = now;
    }
    return layerFrameOf == fPath ? QSizeF(layerFrame) : QSizeF();
}

bool MW::canAddLayer()
{
    QString why;
    const QString fPath = dm ? dm->currentKey : QString();
    if (!developMode())
        why = tr("Layers are part of Develop. Press D to enter Develop first.");
    else if (fPath.isEmpty() || !developProperties || !imageView)
        why = tr("There is no photo open in Develop to put a layer on.");
    else if (currentIsVideo())
        why = tr("A video cannot have layers.");
    else if (layerPlacing)
        why = tr("The last layer is still being placed.");
    else if (layerFrameSize().isEmpty())
        why = tr("The photo is still being prepared for Develop. Try again in a moment.");
    if (why.isEmpty()) return true;
    if (G::popup) G::popup->showPopup(why, 3000);
    return false;
}

/* ---- Pasting ---- */

void MW::pasteInDevelop()
{
/*
    Cmd+V in Develop: a copied picture becomes a pixel layer. Copied FILES paste into the
    folder, as they do everywhere else.
*/
    if (G::isLogger) G::log("MW::pasteInDevelop");
    if (!ClipboardImage::Available()) {
        if (Utilities::clipboardHasUrls()) { pasteFiles(mouseOverFolderPath); return; }
        if (G::popup)
            G::popup->showPopup(tr("There is no picture to paste. Copy a selection in "
                                   "Photoshop or another app first."), 3000);
        return;
    }
    pasteLayer();
}

void MW::pasteLayer()
{
    if (G::isLogger) G::log("MW::pasteLayer");
    if (!canAddLayer()) return;
    G::popup->showPopupNow(tr("Reading the copied picture…"), 0);
    QString err;
    const QImage image = ClipboardImage::Read(&err);
    if (image.isNull()) {
        G::popup->reset();
        G::issue("Warning", "Clipboard picture not read: " + err, "MW::pasteLayer");
        G::popup->showPopup(err.isEmpty() ? tr("The copied picture could not be read.")
                                          : err, 4000);
        return;
    }
    LayerRequest q;
    q.name = tr("Pasted");
    q.action = tr("Paste layer");
    q.fromClipboard = true;
    q.read = [image](QString *) { return image; };
    placeLayer(q);
}

void MW::layerFromFile()
{
/*
    The 16-bit route, and the one that keeps transparency on every platform: a PNG or TIFF
    saved from Photoshop.
*/
    if (G::isLogger) G::log("MW::layerFromFile");
    if (!canAddLayer()) return;
    const QString key = "Develop/layerFolder";
    const QString file = QFileDialog::getOpenFileName(
        this, tr("Layer from File"),
        settings->value(key, QFileInfo(VersionKey::sourceOf(dm->currentKey)).path())
            .toString(),
        tr("Pictures") + " (*.png *.tif *.tiff *.jpg *.jpeg *.webp *.bmp)");
    if (file.isEmpty() || !canAddLayer()) return;
    const QFileInfo info(file);
    settings->setValue(key, info.path());

    LayerRequest q;
    q.name = info.completeBaseName();
    q.action = tr("Layer from file");
    q.source = info.fileName();
    q.read = [file](QString *err) {
        QImageReader reader(file);
        reader.setAutoTransform(true);
        const QImage image = reader.read();
        if (image.isNull() && err)
            *err = tr("%1 could not be read: %2")
                       .arg(QFileInfo(file).fileName(), reader.errorString());
        return image;
    };
    placeLayer(q);
}

void MW::placeLayer(const LayerRequest &q)
{
/*
    Store the pixels and decide where they go: where they came from on this photo if they
    are found there, else the middle of the view at their own size (one layer pixel to one
    photo pixel). Off the GUI thread -- the search takes about a second on a large photo.
*/
    const QString fPath = dm->currentKey;
    const LayerPhoto photo = layerPhoto();
    const QSizeF frame = layerFrameSize();
    const QPointF centerNorm = imageView->viewCenterNorm();
    const QPointF center(centerNorm.x() * frame.width(), centerNorm.y() * frame.height());

    layerPlacing = true;
    G::popup->showPopupNow(tr("Placing the layer…"), 0);

    auto done = [this, fPath, q](const PixelContent &content, const QImage &thumb,
                                 bool matched, bool opaque, const QString &err) {
        layerPlacing = false;
        G::popup->reset();
        if (!err.isEmpty()) {
            G::issue("Warning", "Layer not added: " + err, "MW::placeLayer", -1, fPath);
            G::popup->showPopup(err, 5000);
            return;
        }
        layersTouched.insert(VersionKey::sourceOf(fPath));
        if (!dm || fPath != dm->currentKey || !developMode() || !developProperties) {
            tidyLayers(VersionKey::sourceOf(fPath));
            G::popup->showPopup(tr("The layer was not added: the photo it was for is no "
                                   "longer open in Develop."), 4000);
            return;
        }
        layerTried.insert(content.asset);
        developProperties->setLayerThumb(content.asset, thumb);
        if (!developProperties->addPixelLayer(fPath, content, q.name, q.action)) return;
        developProperties->setLayerTool(LayerTool::Move);
        QString say = matched
            ? tr("The layer is where it came from on this photo.\n"
                 "Drag to move it, a corner to resize it, and press Return when done.")
            : tr("The layer matches nothing on this photo, so it is in the middle of the "
                 "view.\nDrag it into place, a corner to resize it, and press Return when "
                 "done.");
        if (opaque && q.fromClipboard)
            say += "\n\n" + tr("It arrived without transparency. If it had soft edges, save "
                               "it as a PNG or TIFF and use Layer from File.");
        G::popup->showPopup(say, opaque && q.fromClipboard ? 8000 : 5000);
    };

    layerPool->start(guardedJob(this, "Placing a layer", "MW::placeLayer", fPath,
                                [this, fPath, q, photo, frame, center, done]() {
        auto finish = [this, done](const PixelContent &c, const QImage &thumb, bool matched,
                                   bool opaque, const QString &err) {
            QMetaObject::invokeMethod(this, [=] { done(c, thumb, matched, opaque, err); });
        };
        QString err;
        PixelContent c;
        const QImage whole = q.read(&err);
        if (whole.isNull()) {
            finish(c, QImage(), false, false,
                   err.isEmpty() ? tr("The picture could not be read.") : err);
            return;
        }
        const QImage image = ClipboardImage::Trimmed(whole);
        if (image.isNull()) {
            finish(c, QImage(), false, false,
                   tr("The picture is completely transparent, so there is nothing to add."));
            return;
        }
        c.asset = LayerAssets::AddPixels(fPath, image, &err);
        if (c.asset.isEmpty()) {
            finish(c, QImage(), false, false,
                   tr("The layer could not be saved beside the photo. %1").arg(err));
            return;
        }
        c.w = image.width();
        c.h = image.height();
        c.source = q.source;

        LayerMatch::Result at;
        if (photo.whole) {
            const QImage seen = photo.whole(3000);
            if (!seen.isNull()) at = LayerMatch::Find(image, seen, photo.full);
        }
        G::issue("Info", QString("Layer %1 x %2: %3 matches, %4 agree, %5")
                             .arg(c.w).arg(c.h).arg(at.matches).arg(at.inliers)
                             .arg(at.ok ? at.oneToOne ? "placed one to one" : "placed"
                                        : "not placed"),
                 "MW::placeLayer", -1, fPath);
        const double longEdge = std::max(frame.width(), frame.height());
        if (at.ok && at.oneToOne) {
            /* To the exact pixel, judged on the photo's own pixels. */
            QPoint corner = at.topLeft.toPoint();
            const int reach = LayerMatch::kReach + 2;
            const QRect want = LayerMatch::SolidSquare(image, 512).translated(corner)
                                   .adjusted(-reach, -reach, reach, reach)
                                   .intersected(QRect(QPoint(0, 0), photo.full));
            const QImage patch = want.isEmpty() ? QImage() : photo.patch(want);
            if (!patch.isNull())
                corner = LayerMatch::Refine(image, patch, want.topLeft(), at.topLeft);
            PixelLayer::place(c, corner, 1.0, frame.width(), frame.height());
            if (c.source.isEmpty()) c.source = VersionKey::displayName(fPath);
        }
        else if (at.ok) {
            c.cx = at.center.x() / frame.width();
            c.cy = at.center.y() / frame.height();
            c.size = c.w * at.scale / longEdge;
            c.rotation = at.rotation;
            if (c.source.isEmpty()) c.source = VersionKey::displayName(fPath);
        }
        else {
            const QPointF corner(std::round(center.x() - c.w / 2.0),
                                 std::round(center.y() - c.h / 2.0));
            PixelLayer::place(c, corner, 1.0, frame.width(), frame.height());
        }
        /* Decoded here, so the first render has it. */
        const auto pixels = LayerAssets::Pixels(fPath, c.asset, &err);
        if (!pixels) { finish(c, QImage(), false, false, err); return; }
        finish(c, layerThumbOf(*pixels), at.ok, !ClipboardImage::HasTransparency(whole),
               QString());
    }, [done]() {
        done(PixelContent(), QImage(), false, false,
             tr("The layer could not be added: something went wrong while placing it. The "
                "issue log has the details."));
    }));
}

QImage MW::layerThumbOf(const PixelLayer::Source &pixels)
{
/*
    A layer's thumbnail, from the smallest of its halved copies that is large enough.
    Those are Rec.2020 at gamma 2.2, premultiplied (PixelLayer::Bitmap).
*/
    int k = 0;
    while (std::max(pixels.width(), pixels.height()) >> (k + 1) >= 128) ++k;
    const auto level = pixels.level(k);
    if (!level || !level->isValid()) return QImage();
    QImage t(level->w, level->h, QImage::Format_RGBA64_Premultiplied);
    if (t.isNull()) return QImage();
    for (int y = 0; y < level->h; ++y)
        std::memcpy(t.scanLine(y), level->px.data() + size_t(y) * level->w * 4,
                    size_t(level->w) * 4 * sizeof(quint16));
    t = t.convertToFormat(QImage::Format_RGBA64);
    t.setColorSpace(QColorSpace(QColorSpace::Primaries::Bt2020,
                                QColorSpace::TransferFunction::Gamma, 2.2f));
    t.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    return t.convertToFormat(QImage::Format_ARGB32_Premultiplied)
            .scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

/* ---- Reading ---- */

bool MW::layersReady(const QString &fPath)
{
/*
    Are the current image's layers decoded, so that rendering it will not wait on a file?
    If not, read them on the worker, saying so if it takes a moment, and render when they
    are in: false tells the caller to leave the picture up as it is. Each is asked for once
    per visit: one that cannot be read, or that the cache had to let go, must not loop.
*/
    if (!developProperties) return true;
    if (layerTriedFor != fPath) {
        layerTriedFor = fPath;
        layerTried.clear();
    }
    QVector<PixelContent> need;
    for (const PixelContent &c : developProperties->pixelLayers()) {
        if (layerTried.contains(c.asset) &&
            (c.eraseAsset.isEmpty() || layerTried.contains(c.eraseAsset)))
            continue;
        need << c;
    }
    if (need.isEmpty()) return true;        // whatever another image's read is doing
    if (layerReading) return false;         // that one renders when it is done, and asks again

    layerReading = true;
    QTimer::singleShot(250, this, [this] {
        if (!layerReading || !developMode()) return;
        layerReadingShown = true;
        G::popup->showPopupNow(tr("Reading layers…"), 0);
    });
    struct Read { QString asset, problem; QImage thumb; };
    auto done = [this, fPath, need](const QVector<Read> &read) {
        layerReading = false;
        if (layerReadingShown) { layerReadingShown = false; G::popup->reset(); }
        if (layerTriedFor == fPath)
            for (const PixelContent &c : need) layerTried << c.asset << c.eraseAsset;
        for (const Read &r : read) {
            developProperties->setLayerProblem(r.asset, r.problem);
            developProperties->setLayerThumb(r.asset, r.thumb);
        }
        if (developMode()) renderDevelopPreview(false);
    };
    layerPool->start(guardedJob(this, "Reading layers", "MW::layersReady", fPath,
                                [this, fPath, need, done]() {
        QVector<Read> read;
        for (const PixelContent &c : need) {
            Read r;
            r.asset = c.asset;
            const auto pixels = LayerAssets::Pixels(fPath, c.asset, &r.problem);
            if (pixels) {
                r.thumb = layerThumbOf(*pixels);
                if (!c.eraseAsset.isEmpty())
                    LayerAssets::Erase(fPath, c.eraseAsset, &r.problem);
            }
            read << r;
        }
        QMetaObject::invokeMethod(this, [done, read] { done(read); });
    }, [done]() { done({}); }));
    return false;
}

/* ---- The canvas tool ---- */

void MW::onLayerToolChanged(int mode, const PixelContent &content)
{
    if (!imageView) return;
    /* The crop tool has the canvas while Transform is open: close it, which commits it. */
    if (mode != LayerTool::Off && developTransformVisible) toggleDevelopTransform();
    imageView->setLayerTool(mode, content, layerFrameSize());
}

void MW::toggleLayerTool(int mode)
{
    if (!developMode()) {
        if (G::popup)
            G::popup->showPopup(tr("Layers are part of Develop. Press D to enter Develop "
                                   "first."), 3000);
        return;
    }
    if (!developProperties) return;
    developProperties->setLayerTool(developProperties->layerTool() == mode
                                    ? int(LayerTool::Off) : mode);
}

/* ---- Baking the eraser ---- */

void MW::bakeLayer(bool onlyIfSlow)
{
/*
    Turn the active layer's eraser strokes into a bitmap. The picture does not change and
    the layer's own pixels are kept, so Restore works as before. Asked for with the panel's
    Bake button, or after a stroke, when it is done only if the strokes have become slow to
    draw or large to store: every History step holds all of them.
*/
    if (!developProperties || layerBaking) return;
    constexpr int kManyBytes = 48 * 1024;
    constexpr int kSlowMs = 150;
    const QString fPath = dm ? dm->currentKey : QString();
    const PixelContent was = developProperties->activePixels();
    if (fPath.isEmpty() || was.asset.isEmpty()) return;
    if (PixelLayer::strokesOf(was.eraseStrokes).isEmpty()) return;
    if (onlyIfSlow && was.eraseStrokes.size() < kManyBytes &&
        PixelLayer::lastEraseMs() < kSlowMs)
        return;
    if (G::isLogger) G::log("MW::bakeLayer", onlyIfSlow ? "automatic" : "asked for");

    layerBaking = true;
    developProperties->setLayerBaking(true);
    if (!onlyIfSlow) G::popup->showPopupNow(tr("Baking the eraser strokes…"), 0);

    auto done = [this, fPath, was, onlyIfSlow](const QString &asset, const QString &err) {
        layerBaking = false;
        layersTouched.insert(VersionKey::sourceOf(fPath));
        if (developProperties) developProperties->setLayerBaking(false);
        if (!onlyIfSlow) G::popup->reset();
        if (asset.isEmpty()) {
            const QString msg = tr("The eraser strokes could not be baked. They still work "
                                   "as they are. %1").arg(err);
            /* Once an image: an automatic bake is tried again after every stroke. */
            if (onlyIfSlow) maskNotice("bake|" + fPath, msg);
            else {
                G::issue("Warning", msg, "MW::bakeLayer", -1, fPath);
                G::popup->showPopup(msg, 5000);
            }
            return;
        }
        layerTried.insert(asset);
        const bool used = developProperties &&
                          developProperties->eraserBaked(fPath, was, asset);
        if (onlyIfSlow) return;
        G::popup->showPopup(used
            ? tr("The eraser strokes are baked. Opt still restores.")
            : tr("The layer changed while its strokes were being baked, so they were left "
                 "as they are."), 3000);
    };
    layerPool->start(guardedJob(this, "Baking eraser strokes", "MW::bakeLayer", fPath,
                                [this, fPath, was, done]() {
        QString err, asset;
        std::shared_ptr<const PixelLayer::EraseMap> baked;
        if (!was.eraseAsset.isEmpty())
            baked = LayerAssets::Erase(fPath, was.eraseAsset, &err);
        if (was.eraseAsset.isEmpty() || baked)
            asset = LayerAssets::AddErase(fPath, PixelLayer::bakeErase(was, baked.get()),
                                          &err);
        if (!asset.isEmpty()) LayerAssets::Erase(fPath, asset, &err);       // decoded
        QMetaObject::invokeMethod(this, [done, asset, err] { done(asset, err); });
    }, [done]() { done(QString(), QString()); }));
}

/* ---- Cleaning up ---- */

void MW::tidyLayers(const QString &source, bool cleared)
{
/*
    Delete the stored pixels nothing can ask for any more: a layer deleted and its History
    gone, a bake that was undone and painted over. Only for an image whose stored pixels
    changed this session, a while after it was left, and only when every recipe, version
    and History step could be read (layerAssetsInUse): these pixels exist nowhere else.
    Not when one of its versions was deleted this session (layersHeld): Edit > Undo brings
    the version back, and its recipe is out of layerAssetsInUse's sight until then.
*/
    if (cleared) layersTouched.insert(source);
    if (source.isEmpty() || !layersTouched.contains(source)) return;
    QTimer::singleShot(3000, this, [this, source] {
        if (!layersTouched.contains(source) || !developProperties) return;
        if (dm && VersionKey::sourceOf(dm->currentKey) == source) return;   // next time
        if (layerPlacing || layerBaking) { tidyLayers(source); return; }
        layersTouched.remove(source);
        if (layersHeld.contains(source)) return;
        if (!QFile::exists(LayerAssets::PathFor(source))) return;
        bool complete = false;
        const QSet<QString> keep = developProperties->layerAssetsInUse(source, &complete);
        if (!complete) {
            G::issue("Info", "Unused layer pixels kept: not every recipe could be read",
                     "MW::tidyLayers", -1, source);
            return;
        }
        layerPool->start(guardedJob(this, "Tidying layers", "MW::tidyLayers", source,
                                    [source, keep]() {
            QString err;
            const int n = LayerAssets::Prune(source, keep, &err);
            if (n < 0)
                G::issue("Warning", "Unused layer pixels not removed: " + err,
                         "MW::tidyLayers", -1, source);
            else if (n > 0)
                G::issue("Info", QString("Removed %1 unused layer picture(s)").arg(n),
                         "MW::tidyLayers", -1, source);
        }, [] {}));
    });
}
