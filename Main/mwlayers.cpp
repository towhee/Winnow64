#include "Main/mainwindow.h"
#include "Main/guardedjob.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layermatch.h"
#include "Develop/Layers/layertool.h"
#include "Develop/selectiontool.h"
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
        why = tr("The last layer or copy is not finished yet. Try again in a moment.");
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

/* ---- Copying from the photo ---- */

bool MW::selectionToolOpen() const
{
    return imageView && imageView->selectionTool()->isActive();
}

bool MW::pixelCopyJob(DevelopProperties::PixelCopyJob &q)
{
    if (!canAddLayer()) return false;
    QString why;
    const SelectionTool *tool = imageView->selectionTool();
    if (tool->isDown() || tool->isDrawing())
        why = tr("The outline is not finished. Press Return to close it, then copy.");
    else if (developProperties->pixelCopyJob(q, &why)) return true;
    if (G::popup) G::popup->showPopup(why, 4000);
    return false;
}

void MW::cutOutPixels(const DevelopProperties::PixelCopyJob &q,
                      OutputTransform::Space space,
                      std::function<void(const QImage &, QPoint, QSize)> use,
                      std::function<void(const QString &)> fail)
{
/*
    The picture is rendered as an export is, from the full-size photo, and only then cut
    down to what the mask covers: the heals, Lens Blur and every slider that measures the
    whole photo come out as they are shown. 16 bits, in the primaries a layer is held in.
*/
    const QString fPath = dm->currentKey;
    developRecipePixels(fPath, q.job,
                        std::make_shared<const DevelopProperties::StackRenderJob::Scope>(
                            q.mask),
                        /*want16Bit*/true, space,
                        [this, fPath, use, fail](bool ok, const QImage &image) {
        if (!ok) {
            fail(tr("Nothing was copied: the photo could not be developed at full size. The "
                    "issue log has the details."));
            return;
        }
        layerPool->start(guardedJob(this, "Copying pixels", "MW::cutOutPixels", fPath,
                                    [this, image, use, fail]() {
            QPoint at;
            const QImage cut = ClipboardImage::Trimmed(image, &at);
            if (!cut.isNull()) { use(cut, at, image.size()); return; }
            QMetaObject::invokeMethod(this, [fail] {
                fail(tr("The mask covers nothing on this photo, so there is nothing to "
                        "copy."));
            });
        }, [fail]() {
            fail(tr("Nothing was copied: something went wrong. The issue log has the "
                    "details."));
        }));
    });
}

void MW::copyToLayer()
{
/*
    Cmd+J: what the active mask covers, as the photo shows it there, becomes a pixel layer
    in the same place (DevelopProperties::addPixelLayer says where in the stack). On a pixel
    layer it duplicates that, which needs no render.
*/
    if (G::isLogger) G::log("MW::copyToLayer");
    if (!canAddLayer()) return;
    if (developProperties->activeIsPixelLayer()) {
        developProperties->duplicateActiveScope();
        return;
    }
    DevelopProperties::PixelCopyJob q;
    if (!pixelCopyJob(q)) return;
    const QString fPath = dm->currentKey;
    layerPlacing = true;
    G::popup->showPopupNow(tr("Copying to a new layer…"), 0);

    auto done = [this, fPath, from = q.from](const PixelContent &content,
                                             const QImage &thumb, const QString &err) {
        layerPlacing = false;
        G::popup->reset();
        if (!err.isEmpty()) {
            G::issue("Warning", "Not copied to a layer: " + err, "MW::copyToLayer", -1,
                     fPath);
            G::popup->showPopup(err, 5000);
            return;
        }
        layersTouched.insert(VersionKey::sourceOf(fPath));
        if (!dm || fPath != dm->currentKey || !developMode() || !developProperties) {
            tidyLayers(VersionKey::sourceOf(fPath));
            G::popup->showPopup(tr("The copy was not added: the photo it was for is no "
                                   "longer open in Develop."), 4000);
            return;
        }
        layerTried.insert(content.asset);
        developProperties->setLayerThumb(content.asset, thumb);
        bool instead = false;
        if (!developProperties->addPixelLayer(fPath, content, tr("%1 copy").arg(from.name),
                                              tr("Copy to layer"), &from, &instead))
            return;
        /* The photo looks the same, so say that something happened. */
        QString say = tr("The copy is a new layer, in the same place. Press %1 to move it.")
                          .arg(QKeySequence("Ctrl+T").toString(QKeySequence::NativeText));
        if (instead)
            say += "\n\n" + tr("It took the place of \"%1\", which had no adjustments. Undo "
                               "brings that back.").arg(from.name);
        G::popup->showPopup(say, instead ? 6000 : 4000);
    };

    cutOutPixels(q, OutputTransform::Space::Layer,
                 [this, fPath, done](const QImage &cut, QPoint at, QSize photo) {
        auto finish = [this, done](const PixelContent &c, const QImage &thumb,
                                   const QString &err) {
            QMetaObject::invokeMethod(this, [=] { done(c, thumb, err); });
        };
        QString err;
        PixelContent c;
        c.asset = LayerAssets::AddPixels(fPath, cut, &err);
        if (c.asset.isEmpty()) {
            finish(c, QImage(),
                   tr("The layer could not be saved beside the photo. %1").arg(err));
            return;
        }
        c.w = cut.width();
        c.h = cut.height();
        c.source = VersionKey::displayName(fPath);
        c.fromPhoto = true;
        PixelLayer::place(c, at, 1.0, photo.width(), photo.height());
        /* Decoded here, so the first render has it. */
        const auto pixels = LayerAssets::Pixels(fPath, c.asset, &err);
        finish(c, pixels ? layerThumbOf(*pixels) : QImage(), pixels ? QString() : err);
    }, [done](const QString &why) { done(PixelContent(), QImage(), why); });
}

void MW::copyPixels()
{
/*
    The same pixels, to the clipboard: for Photoshop, another app, or another photo here.
    Finished even if the user has gone on to another photo meanwhile.
*/
    if (G::isLogger) G::log("MW::copyPixels");
    DevelopProperties::PixelCopyJob q;
    if (!pixelCopyJob(q)) return;
    const QString fPath = dm->currentKey;
    layerPlacing = true;
    G::popup->showPopupNow(tr("Copying pixels…"), 0);

    auto done = [this, fPath](const ClipboardImage::Encoded &encoded, QSize size,
                              const QString &err) {
        layerPlacing = false;
        const bool ok = err.isEmpty() && ClipboardImage::Write(encoded);
        G::popup->reset();
        if (!ok) {
            const QString say = err.isEmpty()
                ? tr("Nothing was copied: the clipboard did not take the picture.") : err;
            G::issue("Warning", "Pixels not copied: " + say, "MW::copyPixels", -1, fPath);
            G::popup->showPopup(say, 5000);
            return;
        }
        G::popup->showPopup(
            tr("Copied %1 x %2 pixels. Paste them in Photoshop or another app, or with %3 "
               "on a photo in Develop.")
                .arg(size.width()).arg(size.height())
                .arg(QKeySequence("Ctrl+V").toString(QKeySequence::NativeText)), 4000);
    };

    cutOutPixels(q, OutputTransform::Space::Rec2020,
                 [this, done](const QImage &cut, QPoint, QSize) {
        const ClipboardImage::Encoded encoded = ClipboardImage::Encode(cut);
        const QString err = encoded.isValid() ? QString()
            : tr("Nothing was copied: the picture could not be encoded.");
        QMetaObject::invokeMethod(this, [=] { done(encoded, cut.size(), err); });
    }, [done](const QString &why) { done(ClipboardImage::Encoded(), QSize(), why); });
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
    const int nc = level->channels();
    for (int y = 0; y < level->h; ++y) {
        const quint16 *s = level->px.data() + size_t(y) * level->w * nc;
        quint16 *o = reinterpret_cast<quint16 *>(t.scanLine(y));
        for (int x = 0; x < level->w; ++x, s += nc, o += 4) {
            for (int c = 0; c < 3; ++c) o[c] = s[c];
            o[3] = nc == 4 ? s[3] : quint16(65535);
        }
    }
    t = t.convertToFormat(QImage::Format_RGBA64);
    t.setColorSpace(QColorSpace(QColorSpace::Primaries::Bt2020,
                                QColorSpace::TransferFunction::Gamma, 2.2f));
    t.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    return t.convertToFormat(QImage::Format_ARGB32_Premultiplied)
            .scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

/* ---- Baking the layers below ---- */

void MW::bakeLayers(int index, bool again)
{
/*
    The photo and its layers, up to one of them, as a single full-frame layer above them
    ("Baking the layers below" in notes/Documentation.md). Rendered as an export is, at
    full size, uncropped, 16 bits, in the primaries a layer is held in. Only ever asked
    for: with the command, or a button in the Layers panel.
*/
    if (G::isLogger) G::log("MW::bakeLayers", QString::number(index));
    if (!canAddLayer()) return;
    DevelopProperties::BakeJob q;
    QString why;
    if (!developProperties->bakeJob(index, again, q, &why)) {
        G::popup->showPopup(why, 4000);
        return;
    }
    const QString fPath = dm->currentKey;
    layerPlacing = true;
    developProperties->setBakingLayers(true);
    G::popup->showPopupNow(
        q.layers == 0   ? tr("Baking the photo to a layer…")
        : q.layers == 1 ? tr("Baking the photo and 1 layer…")
                        : tr("Baking the photo and %1 layers…").arg(q.layers), 0);

    auto done = [this, fPath, q](const PixelContent &content, const QImage &thumb,
                                 const QString &err) {
        layerPlacing = false;
        if (developProperties) developProperties->setBakingLayers(false);
        G::popup->reset();
        if (!err.isEmpty()) {
            G::issue("Warning", "Layers not baked: " + err, "MW::bakeLayers", -1, fPath);
            G::popup->showPopup(err, 5000);
            return;
        }
        layersTouched.insert(VersionKey::sourceOf(fPath));
        if (!dm || fPath != dm->currentKey || !developMode() || !developProperties) {
            tidyLayers(VersionKey::sourceOf(fPath));
            G::popup->showPopup(tr("The baked layer was not added: the photo it was for is "
                                   "no longer open in Develop."), 4000);
            return;
        }
        layerTried.insert(content.asset);
        developProperties->setLayerThumb(content.asset, thumb);
        QString name;
        if (!developProperties->addBaked(fPath, q, content, &name)) return;
        /* The photo looks the same, so say that something happened. */
        G::popup->showPopup(q.again.isEmpty()
            ? tr("Everything under \"%1\" is now also one picture, and Develop works from "
                 "that. The layers are still there: hide or delete \"%1\" to have them back.")
                  .arg(name)
            : tr("\"%1\" is up to date again.").arg(name),
            q.again.isEmpty() ? 6000 : 3000);
    };
    auto fail = [done](const QString &why) { done(PixelContent(), QImage(), why); };

    developRecipePixels(fPath, q.job, nullptr, /*want16Bit*/true,
                        q.beforeLook ? OutputTransform::Space::LayerBeforeLook
                                     : OutputTransform::Space::Layer,
                        [this, fPath, done, fail](bool ok, const QImage &image) {
        if (!ok) {
            fail(tr("Nothing was baked: the photo could not be developed at full size. The "
                    "issue log has the details."));
            return;
        }
        layerPool->start(guardedJob(this, "Baking layers", "MW::bakeLayers", fPath,
                                    [this, fPath, image, done]() {
            QString err;
            PixelContent c;
            c.asset = LayerAssets::AddBaked(fPath, image, &err);
            c.w = image.width();
            c.h = image.height();
            c.source = VersionKey::displayName(fPath);
            QImage thumb;
            if (c.asset.isEmpty())
                err = tr("The baked layer could not be saved beside the photo. %1").arg(err);
            /* Decoded here, so the first render has it. */
            else if (const auto pixels = LayerAssets::Pixels(fPath, c.asset, &err))
                thumb = layerThumbOf(*pixels);
            QMetaObject::invokeMethod(this, [=] { done(c, thumb, err); });
        }, [fail]() {
            fail(tr("Nothing was baked: something went wrong. The issue log has the "
                    "details."));
        }));
    });
}

void MW::onBakeHidesEdit(const QString &name)
{
    if (G::popup)
        G::popup->showPopup(tr("That edit is under \"%1\", so it does not show yet. Bake "
                               "\"%1\" again, or hide it, under Layers.").arg(name), 5000);
}

void MW::renderWithoutFloor(const QString &fPath, const PixelContent &floor)
{
    if (floor.asset.isEmpty() || LayerAssets::IsUsable(fPath, floor.asset)) return;
    if (!developProperties || !dm || fPath != dm->currentKey) return;
    developProperties->setLayerProblem(floor.asset,
        tr("Its picture could not be read, so the layers under it are shown."));
    if (developMode()) developProxyRenderTimer->start(0);
}

/* ---- Reading ---- */

bool MW::layersReady(const QString &fPath)
{
/*
    Are the current image's layers decoded, so that rendering it will not wait on a file?
    If not, read them on the worker, saying so if it takes a moment, and render when they
    are in: false tells the caller to leave the picture up as it is. Each is asked for once
    per visit: one that cannot be read, or that the cache had to let go, must not loop.

    Under a baked layer that hides them they are not drawn, so nothing waits for those:
    only their thumbnails are made (readHiddenLayers).
*/
    if (!developProperties) return true;
    if (layerTriedFor != fPath) {
        LayerAssets::Trim();
        layerTriedFor = fPath;
        layerTried.clear();
        layerHiddenRead.clear();
    }
    const DevelopProperties::StackRenderJob drawn = developProperties->stackJob().onFloor();
    auto isDrawn = [&drawn](const PixelContent &c) {
        if (!drawn.hasFloor() || c.asset == drawn.floor.asset) return true;
        for (const DevelopProperties::StackRenderJob::Scope &L : drawn.scopes)
            if (L.pixels.asset == c.asset) return true;
        return false;
    };
    QVector<PixelContent> need, hidden;
    for (const PixelContent &c : developProperties->pixelLayers()) {
        if (layerTried.contains(c.asset) &&
            (c.eraseAsset.isEmpty() || layerTried.contains(c.eraseAsset)))
            continue;
        if (isDrawn(c)) need << c;
        else if (!developProperties->hasLayerThumb(c.asset)) hidden << c;
    }
    if (need.isEmpty()) {                   // whatever another image's read is doing
        if (!hidden.isEmpty()) readHiddenLayers(fPath, hidden);
        return true;
    }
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

void MW::readHiddenLayers(const QString &fPath, const QVector<PixelContent> &hidden)
{
/*
    Thumbnails for the layers under a baked one. Their pixels are not kept: the decoded
    cache is for what is drawn, and they would push the baked picture out of it.
*/
    if (layerHiddenRead == fPath) return;           // once a visit
    layerHiddenRead = fPath;
    layerPool->start(guardedJob(this, "Reading layers", "MW::readHiddenLayers", fPath,
                                [this, fPath, hidden]() {
        for (const PixelContent &c : hidden) {
            QString problem;
            const QImage thumb = layerThumbOf(LayerAssets::Image(fPath, c.asset, &problem));
            QMetaObject::invokeMethod(this, [this, asset = c.asset, thumb, problem] {
                if (!developProperties) return;
                developProperties->setLayerProblem(asset, problem);
                developProperties->setLayerThumb(asset, thumb);
            });
        }
    }, [] {}));
}

QImage MW::layerThumbOf(const QImage &pixels)
{
    if (pixels.isNull()) return QImage();
    QImage t = pixels.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (t.colorSpace().isValid()) t.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    return t.convertToFormat(QImage::Format_ARGB32_Premultiplied);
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
