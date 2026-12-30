#include "Main/mainwindow.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Samples/colorsamples.h"
#include "Develop/Samples/samplesband.h"
#include "Develop/Samples/samplestore.h"
#include "Develop/outputtransform.h"
#include "Develop/softproof.h"
#include "Utilities/displaycolor.h"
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

void MW::createColorSamples()
{
    /* Before the panels: the color buttons and the Analyze page look for the list. */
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
    });
    connect(colorSamples, &ColorSamples::pickEnded, this, [this] {
        if (imageView) imageView->endColorSample();
    });
}

void MW::createSamplesBand(QWidget *parent, QVBoxLayout *layout)
{
    if (G::isLogger) G::log("MW::createSamplesBand");
    samplesBand = new SamplesBand(colorSamples, parent);
    samplesBand->setExpanded(settings->value("Develop/samplesVisible", false).toBool());
    layout->addWidget(samplesBand);
    connect(samplesBand, &SamplesBand::expandToggled, this, [this](bool expanded) {
        settings->setValue("Develop/samplesVisible", expanded);
    });
    connect(samplesBand, &SamplesBand::samplerClicked, this, &MW::toggleColorSampler);
    connect(samplesBand, &SamplesBand::settingsWanted, this,
            [] { ScreenSampler::askPermission(); });
    connect(samplesBand, &SamplesBand::menuRequested, this, &MW::showSamplesMenu);
    connect(samplesBand, &SamplesBand::sampleMenuRequested, this,
            [this](ColorSamples::Kind kind, int id, QPoint at) {
        showSampleMenu(int(kind), id, at);
    });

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

    connect(developProperties, &DevelopProperties::samplerToggleWanted,
            this, &MW::toggleColorSampler);
    connect(developProperties, &DevelopProperties::analyzeShownChanged,
            this, &MW::showSampleMarks);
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

void MW::toggleColorSampler()
{
/*
    "C" in Develop mode, the action-row pipette, the Samples band's and the Analyze
    page's button: take up the color sampler, or put it down.
*/
    if (G::isLogger) G::log("MW::toggleColorSampler");
    if (colorSamplerOn) { setColorSampler(false); return; }
    QString why;
    if (G::operationMode != G::OperationMode::Develop)
        why = tr("The color sampler works in Develop. Press D to open it.");
    else if (currentIsVideo())
        why = tr("A video cannot be sampled.");
    else if (developTransformVisible)
        why = tr("Close Transform (R) first, then sample colors.");
    if (!why.isEmpty()) {
        if (G::popup) G::popup->showPopup(why, kPopupMs);
        return;
    }
    setColorSampler(true);
}

void MW::setColorSampler(bool on)
{
    if (!imageView || !developProperties || !samplesBand || on == colorSamplerOn) return;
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
        samplesBand->setScreenBlocked(!screenSampler->arm(imageView->samplerCursor()));
        if (!samplesBand->isExpanded()) {
            samplesBand->setExpanded(true);
            settings->setValue("Develop/samplesVisible", true);
        }
    }
    else {
        screenSampler->disarm();
        imageView->endColorSample();
    }
    samplesBand->setArmed(on);
    developProperties->setSamplerArmed(on);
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
        G::popup->showPopup(tr("A photo can have %1 points. Delete one to add another.")
                                .arg(ColorSampling::kMaxPoints), kPopupMs);
}

void MW::onScreenSampled(float r, float g, float b)
{
    if (G::isLogger) G::log("MW::onScreenSampled");
    float rgb[3] = {r, g, b};
    DisplayColor::FromDisplay(rgb);
    colorSamples->select(ColorSamples::Loose, colorSamples->addColor(rgb, false));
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
                      && (colorSamplerOn
                          || (developProperties && developProperties->isAnalyzeShown()));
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

/* ---- The menus ---- */

void MW::showSamplesMenu(QPoint at)
{
    if (G::isLogger) G::log("MW::showSamplesMenu");
    const bool points = !colorSamples->points().isEmpty();
    const bool any = points || !colorSamples->colors().isEmpty();
    QMenu menu(this);
    QAction *copy = menu.addAction(tr("Copy All"));
    copy->setEnabled(any);
    menu.addSeparator();
    QAction *trails = menu.addAction(tr("Start Trails From Here"));
    trails->setEnabled(points);
    QAction *clear = menu.addAction(tr("Clear Points"));
    clear->setEnabled(points);
    menu.addSeparator();
    QAction *help = menu.addAction(tr("Samples help"));
    const QAction *chosen = menu.exec(at);
    if (!chosen) return;
    if (chosen == copy) {
        QGuiApplication::clipboard()->setText(colorSamples->tableText());
        if (G::popup) G::popup->showPopup(tr("Samples copied."), 1500);
    }
    else if (chosen == trails) colorSamples->restartTrails();
    else if (chosen == clear) colorSamples->clearPoints();
    else if (chosen == help) developProperties->samplesHelp();
}

void MW::showSampleMenu(int kind, int id, QPoint at)
{
/*
    Right-click on a sample. What cannot be done now is disabled and says why in its
    text, since a menu item's tooltip is easily missed.
*/
    if (G::isLogger) G::log("MW::showSampleMenu");
    float rgb[3];
    if (!colorSamples->selectedColor(rgb)) return;
    const bool isPoint = kind == ColorSamples::Point;
    const ColorSample *point = isPoint ? colorSamples->point(id) : nullptr;
    const ColorSamples::Color *loose = isPoint ? nullptr : colorSamples->color(id);
    const bool edits = !developTransformVisible && !developProperties->isSpotActive();

    QMenu menu(this);
    QMenu *use = menu.addMenu(tr("Use For"));
    const auto item = [use](const QString &text, const QString &reason) {
        QAction *a = use->addAction(reason.isEmpty() ? text : text + "  (" + reason + ")");
        a->setEnabled(reason.isEmpty());
        return a;
    };
    const QString busy = edits ? QString() : tr("another tool is open");
    QAction *paint = item(tr("Paint"), QString());
    QAction *hue = item(tr("New Point Color"),
                        !edits ? busy
                        : developProperties->hasPointColorRoom() ? QString()
                                                                 : tr("no room for more"));
    QAction *range = item(tr("Add to Color Range"),
                          !edits ? busy
                          : developProperties->canAddColorRangeSample()
                              ? QString() : tr("open a Color Range mask first"));
    QAction *wb = item(tr("White Balance (make it neutral)"),
                       !edits ? busy
                       : !isPoint ? tr("needs a point on the photo") : QString());
    menu.addSeparator();
    QAction *keep = menu.addAction(isPoint || (loose && !loose->keptId)
                                       ? tr("Keep Color") : tr("Color Is Kept"));
    keep->setEnabled(isPoint || (loose && !loose->keptId));
    QAction *copy = menu.addAction(tr("Copy"));
    QAction *del = menu.addAction(isPoint ? tr("Delete Point") : tr("Delete Color"));

    /* point and loose are not used after this: the list can change under a menu. */
    const QPointF where = point ? point->at : QPointF();
    const QAction *chosen = menu.exec(at);
    if (!chosen) return;
    const QColor color = ColorSamples::toColor(rgb);
    if (chosen == paint) {
        developProperties->setPaintColor(color);
        colorSamples->noteUsed(color);
        if (G::popup) G::popup->showPopup(tr("Paint has this color now."), 1500);
    }
    else if (chosen == hue) developProperties->addPointColorFromPixel(rgb[0], rgb[1], rgb[2]);
    else if (chosen == range)
        developProperties->addColorRangeSample(rgb[0], rgb[1], rgb[2]);
    else if (chosen == wb) developProperties->onWbSampled(where.x(), where.y(), false);
    else if (chosen == keep) {
        const bool kept = isPoint ? colorSamples->addColor(rgb, true) != 0
                                  : colorSamples->keepColor(id);
        if (!kept && G::popup)
            G::popup->showPopup(tr("The color could not be kept: %1")
                                    .arg(colorSamples->lastError()), 5000);
    }
    else if (chosen == copy)
        QGuiApplication::clipboard()->setText(
            ColorSampling::headerText() + "\n"
            + ColorSampling::rowText(isPoint ? QString::number(id) : tr("Color"), rgb));
    else if (chosen == del) {
        if (isPoint) colorSamples->removePoint(id);
        else if (!colorSamples->removeColor(id) && G::popup)
            G::popup->showPopup(tr("The color could not be deleted: %1")
                                    .arg(colorSamples->lastError()), 5000);
    }
}
