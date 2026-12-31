#include "Main/mainwindow.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Samples/colorsamples.h"
#include "Develop/Samples/sampledetails.h"
#include "Develop/Samples/samplestore.h"
#include "Develop/outputtransform.h"
#include "Develop/softproof.h"
#include "Utilities/displaycolor.h"
#include "Utilities/msgbox.h"
#include "Utilities/screensampler.h"
#include "Utilities/versionkey.h"
#include <QColorSpace>

/*
    COLOR SAMPLES: THE PART THAT NEEDS THE PHOTO ("Color Samples" in
    notes/Documentation.md). ColorSamples is the list, ImageView takes the clicks on the
    photo and ScreenSampler those elsewhere; this reads the colors, loads and saves the
    points, and hands a sample to the tool the user wants it for.
*/

static constexpr int kPopupMs = 3000;

static QString samplesFullText()
{
    return QObject::tr("There can be %1 samples, counting colors without a point. Delete "
                       "one in Sample Details to add another.")
        .arg(ColorSampling::kMaxSamples);
}

void MW::createColorSamples()
{
    /* Before the panels: the color buttons look for the list. */
    if (G::isLogger) G::log("MW::createColorSamples");
    colorSamples = new ColorSamples(this);
    connect(colorSamples, &ColorSamples::changed, this, [this] {
        /* The photo was renamed or moved since its points were read. */
        if (colorSamples->isDirty() && dm && !QFileInfo::exists(samplesPath))
            samplesPath = VersionKey::sourceOf(dm->currentKey);
        showSampleMarks();
    });
    connect(colorSamples, &ColorSamples::pickRequested, this, [this] {
        setColorSampler(false);
        if (imageView) imageView->beginColorSample(true);
        showSampleWaiting();
    });
    connect(colorSamples, &ColorSamples::pickEnded, this, [this] {
        if (imageView) imageView->endColorSample();
        showSampleWaiting();
    });
}

void MW::connectColorSampler()
{
    if (G::isLogger) G::log("MW::connectColorSampler");
    screenSampler = new ScreenSampler(this);
    connect(screenSampler, &ScreenSampler::sampled, this, &MW::onScreenSampled);
    connect(screenSampler, &ScreenSampler::exitWanted, this,
            [this] { setColorSampler(false); });
    connect(screenSampler, &ScreenSampler::failed, this, [] {
        if (G::popup)
            G::popup->showPopup(tr("The screen could not be read there. Some Linux "
                                   "desktops (Wayland) do not allow it."), kPopupMs);
    });

    imageView->readShownColor = [this](QPointF at, double rgb[3]) {
        return shownColorSrgb(at.x(), at.y(), rgb);
    };
    connect(imageView, &ImageView::colorSampled, this, &MW::onColorSampled);
    connect(imageView, &ImageView::colorSampleMoved, this,
            [this](int number, QPointF at, bool done) {
        QPointF shown;
        double c[3];
        if (!imageView->photoNormToShown(at, shown)
            || !shownColorSrgb(shown.x(), shown.y(), c)) return;
        const float rgb[3] = {float(c[0]), float(c[1]), float(c[2])};
        colorSamples->movePoint(number, at, rgb, done);
    });
    connect(imageView, &ImageView::colorSampleClicked, this,
            [this](int number) { colorSamples->select(ColorSamples::Point, number); });
    connect(imageView, &ImageView::screenSampleWanted, screenSampler,
            &ScreenSampler::readAt);
    connect(imageView, &ImageView::colorSampleExited, this, &MW::cancelColorSampler);

    /* The droppers wait for a color too, and a sample will do (giveSample). */
    for (const auto dropper : {&DevelopProperties::wbDropperBegin,
                               &DevelopProperties::wbDropperEnd,
                               &DevelopProperties::pointColorPickBegin,
                               &DevelopProperties::pointColorPickEnd})
        connect(developProperties, dropper, this, &MW::showSampleWaiting);
    /* One tool has the photo at a time: another one taken up puts the sampler down. */
    const auto away = [this] { cancelColorSampler(); };
    connect(developProperties, &DevelopProperties::wbDropperBegin, this, away);
    connect(developProperties, &DevelopProperties::pointColorPickBegin, this, away);
    connect(developProperties, &DevelopProperties::detailPickBegin, this, away);
    connect(developProperties, &DevelopProperties::lensFocusPickBegin, this, away);
    connect(developProperties, &DevelopProperties::spotActiveChanged, this,
            [this](bool active) { if (active) cancelColorSampler(); });
    connect(developProperties, &DevelopProperties::layerToolChanged, this, [this](int mode) {
        if (mode != LayerTool::Off && colorSamplerOn) setColorSampler(false);
    });
    /* Sent again for the same mask whenever the panel is rebuilt: only another tool, or
       the first, is the user turning to a mask. */
    connect(developProperties, &DevelopProperties::maskEditBegin, this, [this](int tool) {
        if (colorSamplerOn && tool != samplesMaskTool) setColorSampler(false);
        samplesMaskTool = tool;
    });
    connect(developProperties, &DevelopProperties::maskEditEnd, this,
            [this] { samplesMaskTool = -1; });
}

/* ---- The sampler ---- */

QString MW::colorSamplerBlocked() const
{
    if (G::operationMode != G::OperationMode::Develop)
        return tr("The color sampler works in Develop. Press D to open it.");
    if (currentIsVideo()) return tr("A video cannot be sampled.");
    if (developTransformVisible) return tr("Close Transform (R) first, then sample colors.");
    return QString();
}

void MW::toggleColorSampler()
{
/*
    "C" in Develop mode, Get sample in the pipette's menu and the Sample Details window's
    button: take up the color sampler, or put it down.
*/
    if (G::isLogger) G::log("MW::toggleColorSampler");
    if (colorSamplerOn) { setColorSampler(false); return; }
    const QString why = colorSamplerBlocked();
    if (!why.isEmpty()) {
        if (G::popup) G::popup->showPopup(why, kPopupMs);
        return;
    }
    setColorSampler(true);
}

void MW::setColorSampler(bool on)
{
    if (!imageView || !developProperties || !screenSampler || on == colorSamplerOn) return;
    if (G::isLogger) G::log("MW::setColorSampler", QVariant(on).toString());
    if (on) {
        colorSamples->cancelPick();
        developProperties->cancelWbDropper();
        developProperties->cancelPointColorPick();
        developProperties->cancelDetailPick();
        developProperties->cancelLensFocusPick();
        if (developProperties->isSpotActive()) developProperties->onSpotToolToggled(false);
        developProperties->setLayerTool(LayerTool::Off);
    }
    colorSamplerOn = on;
    if (on) {
        imageView->beginColorSample(false);
        static bool told = false;               // once a session; the menu goes on saying so
        if (!screenSampler->arm(imageView->samplerCursor()) && !told) {
            told = true;
            if (G::popup)
                G::popup->showPopup(tr("The photo can be sampled, but not other apps' "
                                       "windows until macOS allows it. Click the color "
                                       "sampler button to allow it."), 6000);
        }
    }
    else {
        screenSampler->disarm();
        imageView->endColorSample();
    }
    if (sampleDetails) sampleDetails->setArmed(on);
    if (developSamplerBtn) {
        developSamplerBtn->setIcon(DevelopProperties::dropperIcon(
            on, developSamplerBtn->iconSize().width()));
        developSamplerBtn->setActive(on);
    }
    showSampleMarks();
}

void MW::cancelColorSampler()
{
    /* Either use of it: a color button waiting for its color, or the sampler itself. */
    if (!colorSamples) return;
    colorSamples->cancelPick();
    setColorSampler(false);
}

bool MW::colorSamplerActive() const
{
    return colorSamplerOn || (colorSamples && colorSamples->pickWaiting());
}

void MW::onColorSampled(QPointF at)
{
    if (G::isLogger) G::log("MW::onColorSampled");
    QPointF shown;
    double c[3];
    if (!imageView->photoNormToShown(at, shown)) return;
    if (!shownColorSrgb(shown.x(), shown.y(), c)) {
        if (G::popup)
            G::popup->showPopup(tr("The photo is still being prepared for Develop. Try "
                                   "again in a moment."), kPopupMs);
        return;
    }
    const float rgb[3] = {float(c[0]), float(c[1]), float(c[2])};
    if (colorSamples->pickWaiting()) { colorSamples->finishPick(rgb); return; }
    if (const int number = colorSamples->addPoint(at, rgb))
        colorSamples->select(ColorSamples::Point, number);
    else if (G::popup)
        G::popup->showPopup(samplesFullText(), kPopupMs);
}

void MW::onScreenSampled(float r, float g, float b)
{
    if (G::isLogger) G::log("MW::onScreenSampled");
    float rgb[3] = {r, g, b};
    DisplayColor::FromDisplay(rgb);
    const int id = colorSamples->addColor(rgb, false);
    if (id == 0) {
        if (G::popup) G::popup->showPopup(samplesFullText(), kPopupMs);
        return;
    }
    colorSamples->select(ColorSamples::Loose, id);
    /* It leaves no mark on the photo, so without the window nothing would show it. */
    if (G::popup && !(sampleDetails && sampleDetails->isVisible()))
        G::popup->showPopup(tr("Color added to the samples."), 1500);
}

/* ---- Reading the picture ---- */

bool MW::shownColorAt(double xFraction, double yFraction, double rgb[3]) const
{
    /* The mean around a place on the picture on the loupe, 0 to 1 in its own space. */
    return ColorSampling::meanAt(developShownImage, xFraction, yFraction, rgb);
}

bool MW::shownColorSrgb(double xFraction, double yFraction, double rgb[3]) const
{
    if (!shownColorAt(xFraction, yFraction, rgb)) return false;
    /* A soft proof is rendered into the space it proofs (Develop/softproof.h). For a
       printer the output step has already brought it to the display. */
    if (developProof.active() && !developProof.usesPrinter()) {
        const QColorSpace from = OutputTransform::ColorSpaceOf(developProof.renderSpace());
        const QColor c = from.transformationToColorSpace(QColorSpace(QColorSpace::SRgb))
                             .map(QColor::fromRgbF(float(rgb[0]), float(rgb[1]),
                                                   float(rgb[2])));
        rgb[0] = c.redF();
        rgb[1] = c.greenF();
        rgb[2] = c.blueF();
    }
    return true;
}

void MW::rereadSamples()
{
    /* Every render, so a slider drag moves the dots. The picture must be the current
       photo's, and in its own colors: Visualize Range shows most of it gray. */
    if (!colorSamples || colorSamples->points().isEmpty() || !imageView || !dm) return;
    if (developShownImage.isNull() || developShownPath != dm->currentKey
        || samplesPath != VersionKey::sourceOf(dm->currentKey)
        || (developProperties && developProperties->isPointColorVisualized())) return;
    colorSamples->reread([this](QPointF at, float rgb[3]) {
        QPointF shown;
        double c[3];
        if (!imageView->photoNormToShown(at, shown)
            || !shownColorSrgb(shown.x(), shown.y(), c)) return false;
        for (int k = 0; k < 3; ++k) rgb[k] = float(c[k]);
        return true;
    });
}

void MW::showSampleMarks()
{
    if (!imageView || !colorSamples) return;
    QVector<ImageView::SampleMark> marks;
    const bool show = G::operationMode == G::OperationMode::Develop
                      && (colorSamplerOn || (sampleDetails && sampleDetails->isVisible()));
    if (show)
        for (const ColorSample &s : colorSamples->points()) {
            ImageView::SampleMark m;
            m.number = s.number;
            m.at = s.at;
            m.color = ColorSamples::toColor(s.now);
            m.lit = colorSamples->selectedKind() == ColorSamples::Point
                    && colorSamples->selectedId() == s.number;
            marks << m;
        }
    imageView->setSampleMarks(marks);
}

/* ---- With the photo ---- */

void MW::loadSamples(const QString &fPath)
{
    /* The versions of a photo share its points, so going between them reads nothing. */
    if (!colorSamples) return;
    const QString file = fPath.isEmpty() ? QString() : VersionKey::sourceOf(fPath);
    if (file == samplesPath) return;
    if (G::isLogger) G::log("MW::loadSamples", file);
    flushSamples();
    colorSamples->cancelPick();
    samplesPath = file;
    colorSamples->setPoints(file.isEmpty() ? QVector<ColorSample>()
                                           : SampleStore::Read(file));
}

void MW::flushSamples()
{
    if (!colorSamples || !colorSamples->isDirty() || samplesPath.isEmpty()) return;
    if (G::isLogger) G::log("MW::flushSamples", samplesPath);
    colorSamples->setSaved();           // tried once: not again on every image change
    if (!QFileInfo::exists(samplesPath)) return;        // deleted, and its points with it
    QString why;
    if (!SampleStore::Write(samplesPath, colorSamples->points(), &why) && G::popup)
        G::popup->showPopup(tr("The sample points of %1 were not saved: %2")
                                .arg(QFileInfo(samplesPath).fileName(), why), 5000);
}

void MW::rotateSamples(const QString &file, int degrees)
{
    if (!colorSamples) return;
    if (file == samplesPath) { colorSamples->turnPoints(degrees); return; }
    QVector<ColorSample> points = SampleStore::Read(file);
    if (points.isEmpty()) return;
    ColorSampling::turn(points, degrees);
    QString why;
    if (!SampleStore::Write(file, points, &why) && G::popup)
        G::popup->showPopup(tr("The sample points of %1 were not turned: %2")
                                .arg(QFileInfo(file).fileName(), why), 5000);
}

/* ---- A sample for whatever waits for a color ---- */

QString MW::sampleWaitedFor(bool *needsPoint) const
{
    /* A color button's Pick From Photo, or an armed dropper. */
    if (needsPoint) *needsPoint = false;
    if (colorSamples && colorSamples->pickWaiting()) {
        const QString name = colorSamples->pickName();
        return name.isEmpty() ? tr("Color") : name;
    }
    if (!developProperties) return QString();
    if (developProperties->isPointColorPickActive()) return tr("Point Color");
    if (developProperties->isWbDropperActive()) {
        if (needsPoint) *needsPoint = true;
        return tr("White Balance");
    }
    return QString();
}

bool MW::giveSample(int kind, int id)
{
    bool needsPoint = false;
    if (sampleWaitedFor(&needsPoint).isEmpty()) return false;
    if (G::isLogger) G::log("MW::giveSample");
    const ColorSample *point = kind == ColorSamples::Point ? colorSamples->point(id) : nullptr;
    const ColorSamples::Color *loose = point ? nullptr : colorSamples->color(id);
    if (!point && !loose) return true;                      // gone under an open menu
    if (needsPoint) {
        if (point) {
            const QPointF at = point->at;
            developProperties->onWbSampled(at.x(), at.y(), false);
        }
        else if (G::popup)
            G::popup->showPopup(tr("White Balance needs a place on the photo. Choose a "
                                   "numbered sample."), kPopupMs);
        return true;
    }
    float rgb[3];
    std::copy_n(point ? point->now : loose->rgb, 3, rgb);
    if (colorSamples->pickWaiting()) colorSamples->finishPick(rgb);
    else developProperties->addPointColorFromPixel(rgb[0], rgb[1], rgb[2]);
    return true;
}

void MW::showSampleWaiting()
{
    if (sampleDetails) sampleDetails->setWaiting(sampleWaitedFor());
}

/* ---- The sampler button's menu ---- */

void MW::showSamplerMenu()
{
/*
    The action row's pipette. A sample is one click: for whatever waits for a color, or
    else it is selected in the Sample Details window, where all that can be done with one
    is found.
*/
    if (G::isLogger) G::log("MW::showSamplerMenu");
    if (G::operationMode != G::OperationMode::Develop) { toggleColorSampler(); return; }
    constexpr int kLatest = ColorSampling::kMaxSamples;     // the window has all
    bool needsPoint = false;
    const QString waits = sampleWaitedFor(&needsPoint);

    QMenu menu(this);
    const QString why = colorSamplerBlocked();
    QAction *get = menu.addAction(colorSamplerOn ? tr("Stop sampling\tEsc")
                                  : why.isEmpty() ? tr("Get sample\tC")
                                                  : tr("Get sample") + "  (" + why + ")");
    get->setEnabled(colorSamplerOn || why.isEmpty());
    /* Queued: the sampler's overlays must not come up under a menu that is closing. */
    connect(get, &QAction::triggered, this, &MW::toggleColorSampler, Qt::QueuedConnection);
    connect(menu.addAction(tr("Sample details...")), &QAction::triggered,
            this, &MW::openSampleDetails);
    if (!ScreenSampler::havePermission())
        connect(menu.addAction(tr("Allow sampling other apps...")), &QAction::triggered,
                this, [] { ScreenSampler::askPermission(); });
    menu.addSeparator();

    if (!waits.isEmpty())
        menu.addAction(tr("Choose a sample for: %1").arg(waits))->setEnabled(false);
    /* The swatch, and a point's number, by the user's wish: the rest is in the tooltip. */
    menu.setToolTipsVisible(true);
    const auto item = [&](const QString &name, const float rgb[3], int kind, int id) {
        constexpr int kChip = 16;
        const qreal dpr = devicePixelRatioF();
        QPixmap chip(QSize(kChip, kChip) * dpr);
        chip.setDevicePixelRatio(dpr);
        chip.fill(Qt::transparent);
        {
            QPainter p(&chip);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QColor(128, 128, 128));
            p.setBrush(ColorSamples::toColor(rgb));
            p.drawRoundedRect(QRectF(0.5, 0.5, kChip - 1, kChip - 1), 3, 3);
        }
        const QStringList v = ColorSampling::valueTexts(rgb);
        QAction *a = menu.addAction(QIcon(chip), kind == ColorSamples::Point
                                                 ? QString::number(id) : QString());
        a->setToolTip(name + tr("    H %1  S %2  L %3").arg(v.at(3), v.at(4), v.at(5)));
        connect(a, &QAction::triggered, this, [this, kind, id] {
            colorSamples->select(ColorSamples::Kind(kind), id);
            if (!giveSample(kind, id)) openSampleDetails();
        });
    };
    for (const ColorSample &s : colorSamples->points())
        item(s.inFrame ? tr("Point %1").arg(s.number)
                       : tr("Point %1 (outside the crop)").arg(s.number),
             s.now, ColorSamples::Point, s.number);
    const auto &colors = colorSamples->colors();
    /* White Balance can only use a point, and a bare swatch could not say why not. */
    if (!needsPoint)
        for (qsizetype k = qMax(qsizetype(0), colors.size() - kLatest); k < colors.size(); ++k)
            item(tr("Color"), colors.at(k).rgb, ColorSamples::Loose, colors.at(k).id);
    const bool none = colorSamples->points().isEmpty() && colors.isEmpty();
    if (none || (needsPoint && colorSamples->points().isEmpty()))
        menu.addAction(none ? tr("No samples yet")
                            : tr("No samples on this photo"))->setEnabled(false);

    menu.addSeparator();
    QAction *clear = menu.addAction(tr("Clear all samples"));
    clear->setEnabled(!none);
    connect(clear, &QAction::triggered, this, &MW::clearAllSamples, Qt::QueuedConnection);
    connect(menu.addAction(tr("Help")), &QAction::triggered,
            developProperties, &DevelopProperties::samplesHelp);
    menu.exec(QCursor::pos());
}

/* ---- The Sample Details window ---- */

void MW::openSampleDetails()
{
    if (G::isLogger) G::log("MW::openSampleDetails");
    if (!sampleDetails) {
        sampleDetails = new SampleDetails(colorSamples, this);
        connect(sampleDetails, &SampleDetails::sampleClicked, this,
                [this](ColorSamples::Kind kind, int id) {
            colorSamples->select(kind, id);
            giveSample(int(kind), id);
        });
        connect(sampleDetails, &SampleDetails::samplerClicked, this, &MW::toggleColorSampler);
        connect(sampleDetails, &SampleDetails::useMenuWanted, this, [this](QPoint at) {
            QMenu menu(this);
            addSampleUses(&menu);
            menu.exec(at);
        });
        connect(sampleDetails, &SampleDetails::copyMenuWanted, this, [this](QPoint at) {
            QMenu menu(this);
            addSampleCopies(&menu);
            menu.exec(at);
        });
        connect(sampleDetails, &SampleDetails::rowMenuWanted, this, [this](QPoint at) {
            QMenu menu(this);
            addSampleUses(menu.addMenu(tr("Use For")));
            addSampleCopies(menu.addMenu(tr("Copy")));
            const ColorSamples::Color *c = colorSamples->selectedKind() == ColorSamples::Loose
                ? colorSamples->color(colorSamples->selectedId()) : nullptr;
            const bool kept = c && c->keptId;
            QAction *keep = menu.addAction(kept ? tr("Color Is Kept") : tr("Keep Color"));
            keep->setEnabled(!kept);
            connect(keep, &QAction::triggered, this, &MW::keepSample);
            connect(menu.addAction(tr("Delete")), &QAction::triggered,
                    this, &MW::deleteSample);
            menu.exec(at);
        });
        connect(sampleDetails, &SampleDetails::keepClicked, this, &MW::keepSample);
        connect(sampleDetails, &SampleDetails::deleteClicked, this, &MW::deleteSample);
        connect(sampleDetails, &SampleDetails::moreMenuWanted, this, &MW::showSamplesMoreMenu);
        connect(sampleDetails, &SampleDetails::settingsWanted, this,
                [] { ScreenSampler::askPermission(); });
        connect(sampleDetails, &SampleDetails::shownChanged, this, &MW::showSampleMarks);
        connect(sampleDetails, &SampleDetails::closed, this,
                [this] { sampleDetailsWanted = false; });
        sampleDetails->setArmed(colorSamplerOn);
    }
    sampleDetailsWanted = true;
    showSampleWaiting();
    sampleDetails->show();
    sampleDetails->raise();
}

void MW::addSampleUses(QMenu *menu)
{
/*
    What the lit sample can be used for. What cannot be done now is disabled and says why
    in its text, since a menu item's tooltip is easily missed.
*/
    float c[3];
    if (!developProperties || !colorSamples->selectedColor(c)) return;
    const float r = c[0], g = c[1], b = c[2];
    const QColor color = ColorSamples::toColor(c);
    const ColorSample *point = colorSamples->selectedKind() == ColorSamples::Point
                                   ? colorSamples->point(colorSamples->selectedId()) : nullptr;
    const bool isPoint = point != nullptr;
    const QPointF where = point ? point->at : QPointF();
    const QString busy = G::operationMode != G::OperationMode::Develop || currentIsVideo()
                             ? tr("needs a photo in Develop")
                         : developTransformVisible || developProperties->isSpotActive()
                             ? tr("another tool is open") : QString();
    const auto item = [this, menu](const QString &text, const QString &reason,
                                   const std::function<void()> &use) {
        QAction *a = menu->addAction(reason.isEmpty() ? text : text + "  (" + reason + ")");
        a->setEnabled(reason.isEmpty());
        connect(a, &QAction::triggered, this, use);
    };

    item(tr("Paint"), QString(), [this, color] {
        developProperties->setPaintColor(color);
        colorSamples->noteUsed(color);
        if (G::popup) G::popup->showPopup(tr("Paint has this color now."), 1500);
    });
    /* Only those there are: five disabled ones would hide the rest. */
    using Use = DevelopProperties::AnnotationColor;
    if (busy.isEmpty())
        for (const Use which : developProperties->annotationColors()) {
            const QString name = which == Use::Strokes     ? tr("Selected Strokes")
                               : which == Use::Text        ? tr("Text")
                               : which == Use::TextOutline ? tr("Text Outline")
                               : which == Use::ShapeFill   ? tr("Shape Fill")
                                                           : tr("Shape Line");
            item(name, QString(), [this, which, color] {
                developProperties->setAnnotationColor(which, color);
                colorSamples->noteUsed(color);
            });
        }
    menu->addSeparator();
    item(tr("New Point Color"),
         !busy.isEmpty() ? busy : developProperties->hasPointColorRoom()
                                      ? QString() : tr("no room for more"),
         [this, r, g, b] { developProperties->addPointColorFromPixel(r, g, b); });
    item(tr("Add to Color Range"),
         !busy.isEmpty() ? busy : developProperties->canAddColorRangeSample()
                                      ? QString() : tr("open a Color Range mask first"),
         [this, r, g, b] { developProperties->addColorRangeSample(r, g, b); });
    int v[6];
    ColorSampling::values(c, v);
    item(tr("Color Grade Hue: %1").arg(developProperties->gradeRangeName()),
         !busy.isEmpty() ? busy : v[4] < 2 ? tr("a gray has no hue") : QString(),
         [this, r, g, b] { developProperties->setGradeFromSample(r, g, b); });
    item(tr("White Balance (make it neutral)"),
         !busy.isEmpty() ? busy : isPoint ? QString() : tr("needs a point on the photo"),
         [this, where] { developProperties->onWbSampled(where.x(), where.y(), false); });
}

void MW::addSampleCopies(QMenu *menu)
{
    const auto item = [this, menu](const QString &title, const QString &text) {
        connect(menu->addAction(title), &QAction::triggered, this, [text] {
            QGuiApplication::clipboard()->setText(text);
            if (G::popup) G::popup->showPopup(tr("Copied."), 1000);
        });
    };
    float rgb[3];
    QString name;
    if (colorSamples->selectedColor(rgb, &name)) {
        /* The item is what is copied. */
        for (const QString &text : {ColorSampling::hexText(rgb), ColorSampling::rgbText(rgb),
                                    ColorSampling::hslText(rgb)})
            item(text, text);
        item(tr("Row for a Spreadsheet"), ColorSampling::headerText() + "\n"
                                          + ColorSampling::rowText(name, rgb));
        menu->addSeparator();
    }
    item(tr("All Samples for a Spreadsheet"), colorSamples->tableText());
}

void MW::keepSample()
{
    if (G::isLogger) G::log("MW::keepSample");
    float rgb[3];
    if (!colorSamples->selectedColor(rgb)) return;
    const bool kept = colorSamples->selectedKind() == ColorSamples::Point
                          ? colorSamples->addColor(rgb, true) != 0
                          : colorSamples->keepColor(colorSamples->selectedId());
    if (!kept && G::popup)
        G::popup->showPopup(tr("The color could not be kept: %1")
                                .arg(colorSamples->lastError()), 5000);
}

void MW::deleteSample()
{
    if (G::isLogger) G::log("MW::deleteSample");
    const int id = colorSamples->selectedId();
    if (colorSamples->selectedKind() == ColorSamples::Point) colorSamples->removePoint(id);
    else if (!colorSamples->removeColor(id) && G::popup)
        G::popup->showPopup(tr("The color could not be deleted: %1")
                                .arg(colorSamples->lastError()), 5000);
}

void MW::clearAllSamples()
{
/*
    This photo's points and every color. The kept colors were meant to last and are shared
    by all photos, so with any of those the user is asked first.
*/
    if (G::isLogger) G::log("MW::clearAllSamples");
    int kept = 0;
    QVector<int> loose, all;
    for (const ColorSamples::Color &c : colorSamples->colors()) {
        all << c.id;
        if (c.keptId) ++kept;
        else loose << c.id;
    }
    bool keptToo = false;
    if (kept) {
        const auto ret = MsgBox::question(this, tr("Clear All Samples"),
            tr("Delete the colors you have kept too (%1)? They are shared by all photos, "
               "and this cannot be undone.\n\nNo clears the other samples only.").arg(kept),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::No);
        if (ret != QMessageBox::Yes && ret != QMessageBox::No) return;
        keptToo = ret == QMessageBox::Yes;
    }
    colorSamples->clearPoints();
    for (const int id : keptToo ? all : loose) {
        if (colorSamples->removeColor(id)) continue;
        if (G::popup)
            G::popup->showPopup(tr("Not every color could be deleted: %1")
                                    .arg(colorSamples->lastError()), 5000);
        return;
    }
}

void MW::showSamplesMoreMenu(QPoint at)
{
    if (G::isLogger) G::log("MW::showSamplesMoreMenu");
    const bool points = !colorSamples->points().isEmpty();
    QMenu menu(this);
    QAction *trails = menu.addAction(tr("Start Trails From Here"));
    trails->setEnabled(points);
    connect(trails, &QAction::triggered, colorSamples, &ColorSamples::restartTrails);
    QAction *clear = menu.addAction(tr("Clear Points"));
    clear->setEnabled(points);
    connect(clear, &QAction::triggered, colorSamples, &ColorSamples::clearPoints);
    menu.addSeparator();
    connect(menu.addAction(tr("Samples help")), &QAction::triggered,
            developProperties, &DevelopProperties::samplesHelp);
    menu.exec(at);
}
