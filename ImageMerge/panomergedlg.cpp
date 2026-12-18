#include "ImageMerge/panomergedlg.h"
#include "ImageMerge/panomerge.h"
#include "Main/global.h"
#include "Utilities/modelstore.h"
#include "Utilities/htmlwindow.h"
#include "PropertyEditor/propertywidgets.h"   // Slider
#include "Export/exportsettings.h"
#include "ImageFormats/Jxl/jxl.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSlider>
#include <QIntValidator>
#include <QKeyEvent>
#include <QStandardItemModel>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>

/* The preview area: the merge's image with its crop (the outside dimmed), or a
   message -- the stage running, or why there is nothing to show. */
class PanoPreviewView : public QWidget
{
public:
    explicit PanoPreviewView(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumSize(480, 300);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void setImage(const QImage &img, const QRect &crop)
    {
        image = img;
        this->crop = crop;
        message.clear();
        update();
    }
    /* A message over the image (dimmed) or alone. */
    void setMessage(const QString &m, bool keepImage)
    {
        message = m;
        if (!keepImage) image = QImage();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), G::backgroundColor.darker(120));
        if (!image.isNull()) {
            const QSize s = image.size().scaled(size() - QSize(16, 16), Qt::KeepAspectRatio);
            const QRect r(QPoint((width() - s.width()) / 2, (height() - s.height()) / 2), s);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(r, image);
            const double k = double(s.width()) / image.width();
            const QRectF c(r.x() + crop.x() * k, r.y() + crop.y() * k, crop.width() * k,
                           crop.height() * k);
            if (crop.isValid() && crop != image.rect()) {
                QPainterPath outside;
                outside.addRect(QRectF(r));
                outside.addRect(c);
                outside.setFillRule(Qt::OddEvenFill);
                p.fillPath(outside, QColor(0, 0, 0, 150));
                p.setPen(QPen(QColor(255, 255, 255, 140), 0));
                p.drawRect(c);
            }
            if (!message.isEmpty()) p.fillRect(r, QColor(0, 0, 0, 120));
        }
        if (!message.isEmpty()) {
            p.setPen(G::textColor);
            p.drawText(rect().adjusted(24, 24, -24, -24), Qt::AlignCenter | Qt::TextWordWrap,
                       message);
        }
    }

private:
    QImage image;
    QRect crop;
    QString message;
};

/* Return in a value field commits the value and stops there: in a dialog it would also
   press the default button (Merge). */
class ReturnCommits : public QObject
{
public:
    using QObject::QObject;
protected:
    bool eventFilter(QObject *obj, QEvent *e) override
    {
        if (e->type() == QEvent::KeyPress) {
            const int k = static_cast<QKeyEvent *>(e)->key();
            if (k == Qt::Key_Return || k == Qt::Key_Enter) {
                if (auto *le = qobject_cast<QLineEdit *>(obj)) emit le->editingFinished();
                return true;
            }
        }
        return QObject::eventFilter(obj, e);
    }
};

PanoMergeDlg::PanoMergeDlg(const QStringList &paths_, const QString &defaultOut,
                           const PanoMerge::Settings &s, QWidget *parent)
    : QDialog(parent), paths(paths_)
{
    setWindowTitle(tr("Panorama Merge"));
    setStyleSheet(G::css);
    folder = QFileInfo(defaultOut).absolutePath();

    view = new PanoPreviewView(this);
    view->setMessage(tr("Reading the frames..."), false);

    framesLabel = new QLabel(tr("%1 frames").arg(paths.size()));
    framesLabel->setWordWrap(true);

    projCombo = new QComboBox;
    projCombo->addItem(tr("Auto"));
    projCombo->addItem(tr("Spherical"));
    projCombo->addItem(tr("Cylindrical"));
    projCombo->addItem(tr("Perspective"));
    projCombo->setCurrentIndex(std::clamp(s.projection + 1, 0, 3));
    projCombo->setToolTip(tr(
        "Spherical: the frames on the inside of a sphere -- for the widest and tallest "
        "panoramas, a full 360 too. Cylindrical: on a cylinder -- verticals stay "
        "straight; for wide panoramas of modest height. Perspective: on a flat plane -- "
        "every straight line stays straight, but the edges stretch; for narrower "
        "panoramas, architecture. Auto picks by the panorama's field of view."));

    /* Boundary Warp: the slider moves freely; the preview follows on release (or a
       key step), so a drag is not a queue of renders. */
    /* Winnow's slider (PropertyEditor's Slider: a click jumps the knob, the arrow keys
       nudge it) in the Develop and Replace panels' style: a thin groove, a round grey
       knob that turns Apple blue with focus or under the pointer. */
    warpSlider = new Slider(Qt::Horizontal, 1);
    warpSlider->setRange(0, 100);
    warpSlider->setSingleStep(1);
    warpSlider->setPageStep(10);
    warpSlider->setFocusPolicy(Qt::StrongFocus);
    warpSlider->setStyleSheet(
        "QSlider { background: transparent; }"
        "QSlider::groove:horizontal { background: " + G::disabledColor.name() + ";"
            " border: none; height: 3px; }"
        "QSlider::handle:horizontal { background: gray; width: 14px; margin: -6px 0;"
            " height: 8px; border-radius: 7px; }"
        "QSlider::handle:focus, QSlider::handle:hover { background: "
            + G::appleBlue.name() + "; }"
        "QSlider::groove:horizontal:disabled { background: #4b4b4b; }"
        "QSlider::handle:horizontal:disabled { background: #5a5a5a; }");
    warpSlider->setValue(std::clamp(s.boundaryWarp, 0, 100));
    /* The value, editable as the Develop sliders' is (SliderEditor): borderless, right
       aligned, 0-100; Return or leaving the field moves the slider. Named so typed
       digits are not taken as Winnow's shortcuts (MW::focusChange). */
    warpValue = new QLineEdit(QString::number(warpSlider->value()));
    warpValue->setObjectName("DisableGoActions");
    warpValue->setValidator(new QIntValidator(0, 100, warpValue));
    warpValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    warpValue->setFixedWidth(warpValue->fontMetrics().horizontalAdvance("1000") + 8);
    warpValue->setStyleSheet("QLineEdit {background: transparent; border:none;}"
                             "QLineEdit:focus {border-bottom: 1px solid "
                             + G::appleBlue.name() + ";}"
                             "QLineEdit:disabled {color:" + G::disabledColor.name() + ";}");
    warpValue->installEventFilter(new ReturnCommits(warpValue));
    connect(warpValue, &QLineEdit::editingFinished, this, [this]() {
        const int v = std::clamp(warpValue->text().toInt(), 0, 100);
        warpValue->setText(QString::number(v));
        warpSlider->setValue(v);            // the preview follows (valueChanged)
    });
    const QString warpTip = tr("Bend the panorama so its ragged edges reach the "
                               "rectangle, keeping more of the picture than a crop. 0 is "
                               "no warp; 100 fills the rectangle. Straight lines near "
                               "the edges may bend.");
    warpSlider->setToolTip(warpTip);
    warpValue->setToolTip(warpTip);
    auto *warpRow = new QHBoxLayout;
    warpRow->setContentsMargins(0, 0, 0, 0);
    warpRow->addWidget(warpSlider, 1);
    warpRow->addWidget(warpValue);
    connect(warpSlider, &QSlider::valueChanged, this, [this](int v) {
        warpValue->setText(QString::number(v));
        if (!warpSlider->isSliderDown()) requestPreview();
    });
    connect(warpSlider, &QSlider::sliderReleased, this, &PanoMergeDlg::requestPreview);

    cropChk = new QCheckBox(tr("Auto Crop"));
    cropChk->setChecked(s.autoCrop);
    cropChk->setToolTip(tr("Crop to the largest rectangle that is all picture. The crop "
                           "is a Develop crop, so the whole merge is still in the file "
                           "and the crop can be changed."));

    fillChk = new QCheckBox(tr("Fill Edges"));
    fillChk->setChecked(s.fillEdges && ModelStore::isAvailable(ModelStore::Model::Lama));
    fillChk->setToolTip(tr("Paint the empty edges of the canvas with the inpainting "
                           "model (LaMa), so the panorama can be kept uncropped. Large "
                           "areas fill softly. The model is downloaded on first use."));

    autoChk = new QCheckBox(tr("Auto Settings"));
    autoChk->setChecked(s.autoSettings);
    autoChk->setToolTip(tr("Apply Develop's Auto tone to the merged panorama (to its "
                           "crop). The preview shows the merge before it."));

    sizeLabel = new QLabel;
    sizeLabel->setEnabled(false);
    sizeLabel->setWordWrap(true);

    /* The file type. Short names in the box; what each keeps is the note below it. */
    formatCombo = new QComboBox;
    struct Fmt { const char *key, *name, *note; };
    static const Fmt kFormats[] = {
        {"dng", QT_TR_NOOP("DNG"), QT_TR_NOOP(
             "Develops as a raw, in Winnow or Lightroom. The crop and Auto Settings stay "
             "editable.")},
        {"jxl", QT_TR_NOOP("JPEG XL"), QT_TR_NOOP(
             "16-bit floating point with the white balance applied, lossless. The crop "
             "and Auto Settings stay editable in Winnow.")},
        {"tif", QT_TR_NOOP("TIFF"), QT_TR_NOOP(
             "16-bit, rendered: the crop and Auto Settings applied, transparent where "
             "there is no picture.")},
        {"png", QT_TR_NOOP("PNG"), QT_TR_NOOP(
             "16-bit, rendered: the crop and Auto Settings applied, transparent where "
             "there is no picture.")},
        {"jpg", QT_TR_NOOP("JPEG"), QT_TR_NOOP(
             "8-bit, rendered: the crop and Auto Settings applied.")},
    };
    QStringList writable;
    for (const ExportFormat &f : ExportFormats::available()) writable << f.key;
    for (const Fmt &f : kFormats) {
        const QString key = QString::fromLatin1(f.key);
        formatCombo->addItem(tr(f.name), key);
        formatNotes << tr(f.note);
        QString why;
        if (key == "jxl" && !Jxl::Available())
            why = tr("This build of Winnow has no JPEG XL library.");
        else if ((key == "tif" || key == "png" || key == "jpg") && !writable.contains(key))
            why = tr("This build of Winnow cannot write this format.");
        formatUnwritable << why;
    }
    {
        const int at = formatCombo->findData(s.format);
        if (at >= 0) formatCombo->setCurrentIndex(at);
    }
    /* Raws, or not: a JPEG XL may still prove scene-linear (an HDR merge) when it is
       decoded, and analyzed() says so. */
    bool allRaw = true;
    for (const QString &p : std::as_const(paths))
        if (!MergeFrame::IsRaw(QFileInfo(p).suffix().toLower())) allRaw = false;
    updateFormats(allRaw);
    formatNote = new QLabel;
    formatNote->setWordWrap(true);
    formatNote->setEnabled(false);
    /* Wraps to the column; never widens it (the column's width is set below). */
    formatNote->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto showNote = [this]() {
        formatNote->setText(formatCombo->currentData(Qt::ToolTipRole).toString());
    };
    showNote();

    nameEdit = new QLineEdit(QFileInfo(defaultOut).completeBaseName() + "." +
                             formatCombo->currentData().toString());
    nameEdit->setToolTip(tr("Saved in %1").arg(QDir::toNativeSeparators(folder)));

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setVerticalSpacing(10);
    form->addRow(tr("Projection:"), projCombo);
    form->addRow(tr("Boundary Warp:"), warpRow);
    form->addRow(QString(), cropChk);
    form->addRow(QString(), fillChk);
    form->addRow(QString(), autoChk);
    form->addRow(tr("Size:"), sizeLabel);
    form->addRow(tr("Format:"), formatCombo);
    form->addRow(QString(), formatNote);
    form->addRow(tr("Save as:"), nameEdit);

    reason = new QLabel;
    reason->setWordWrap(true);
    reason->setEnabled(false);

    /* Help, at the left of the button row (as Window > Workspace's dialog has it). */
    auto *helpBtn = new QPushButton("?");
    helpBtn->setToolTip(tr("How the panorama merge works"));
    helpBtn->setStyleSheet("background-color: " + G::helpColor.name() + ";");
    helpBtn->setAutoDefault(false);
    helpBtn->setFixedWidth(helpBtn->sizeHint().height() * 2);
    connect(helpBtn, &QPushButton::clicked, this, [this]() {
        const QRect r(mapToGlobal(QPoint(0, 0)), size());
        new HtmlWindow("Winnow - Panorama Merge", ":/Docs/panoramamergehelp.html",
                       QSize(800, 700), r, this);
    });
    auto *escNote = new QLabel(tr("Esc stops merge"));
    escNote->setEnabled(false);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    mergeBtn = buttons->addButton(tr("Merge"), QDialogButtonBox::AcceptRole);
    mergeBtn->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(nameEdit, &QLineEdit::textChanged, this, &PanoMergeDlg::validate);
    /* A new format swaps the name's extension and the note, then re-checks the name. */
    connect(formatCombo, &QComboBox::currentIndexChanged, this, [this, showNote]() {
        showNote();
        nameEdit->setText(QFileInfo(outPath()).fileName());
        validate();
    });
    connect(projCombo, &QComboBox::currentIndexChanged, this, &PanoMergeDlg::requestPreview);
    connect(cropChk, &QCheckBox::toggled, this, &PanoMergeDlg::requestPreview);
    connect(fillChk, &QCheckBox::toggled, this, [this](bool on) {
        /* The model on first use: ensure() asks, downloads and returns once it is on
           disk; declined or failed, the box unticks. */
        if (on && !ModelStore::isAvailable(ModelStore::Model::Lama)
            && !ModelStore::ensure({ModelStore::Model::Lama}, this)) {
            const QSignalBlocker block(fillChk);
            fillChk->setChecked(false);
            return;
        }
        requestPreview();
    });

    /* The controls' column. The preview keeps the size it has at a 1100 px dialog; the
       175 px more of the 1275 px dialog all go to this column, so the projection names,
       the Save as field and the notes have room. */
    auto *sidePanel = new QWidget;
    auto *side = new QVBoxLayout(sidePanel);
    side->setContentsMargins(0, 0, 0, 0);
    side->addWidget(framesLabel);
    side->addSpacing(8);
    side->addLayout(form);
    side->addWidget(reason);
    side->addStretch(1);
    auto *body = new QHBoxLayout;
    body->addWidget(view, 1);
    body->addSpacing(12);
    body->addWidget(sidePanel, 0);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->addWidget(helpBtn);
    buttonRow->addSpacing(12);
    buttonRow->addWidget(escNote);
    buttonRow->addStretch(1);
    buttonRow->addWidget(buttons);

    auto *lay = new QVBoxLayout(this);
    lay->addLayout(body, 1);
    lay->addLayout(buttonRow);
    /* The column's width at the old 1100 px dialog, before the combo widens. */
    const int sideW = sidePanel->sizeHint().width() + 175;
    /* Every item of the projection list fits, "Auto (Cylindrical)" included. */
    projCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    projCombo->setItemText(0, tr("Auto (Cylindrical)"));
    projCombo->setMinimumWidth(projCombo->sizeHint().width() + 24);
    projCombo->setItemText(0, tr("Auto"));
    sidePanel->setFixedWidth(std::max(sideW, sidePanel->sizeHint().width()));
    resize(1275, 640);
    validate();

#ifdef Q_OS_WIN
    Win::setTitleBarColor(winId(), G::backgroundColor);
#endif

    /* The analysis, on its own thread. */
    abortFlag.storeRelease(0);
    const QAtomicInt *abortPtr = &abortFlag;
    const QStringList ps = paths;
    analyzer = QThread::create([this, ps, abortPtr]() {
        QString why;
        PanoMerge::ModelPtr m = PanoMerge::Analyze(ps, abortPtr,
            [this](int done, int of, const QString &what) {
                QMetaObject::invokeMethod(this, [this, done, of, what]() {
                    view->setMessage(tr("%1\n\n%2 of %3").arg(what).arg(done + 1)
                                         .arg(of), false);
                }, Qt::QueuedConnection);
            }, why);
        QMetaObject::invokeMethod(this, [this, m, why]() { analyzed(m, why); },
                                  Qt::QueuedConnection);
    });
    analyzer->setStackSize(8 * 1024 * 1024);
    connect(analyzer, &QThread::finished, analyzer, &QObject::deleteLater);
    connect(analyzer, &QThread::finished, this, [this]() { analyzer = nullptr; });
    analyzer->start(QThread::LowPriority);
}

PanoMergeDlg::~PanoMergeDlg() { stopThreads(); }

void PanoMergeDlg::stopThreads()
{
    abortFlag.storeRelease(1);
    if (analyzer) analyzer->wait();
    if (previewer) previewer->wait();
}

void PanoMergeDlg::analyzed(PanoMerge::ModelPtr m, const QString &why)
{
    if (!m) {
        failure = why.isEmpty() ? tr("The analysis was stopped.") : why;
        view->setMessage(tr("These frames cannot be merged into a panorama:\n\n%1")
                             .arg(failure), false);
        validate();
        return;
    }
    analysis = m;
    abortFlag.storeRelease(0);
    updateFormats(m->sceneReferred);
    QString frames = tr("%1 of %2 frames in the panorama")
                         .arg(m->geo.used.size()).arg(paths.size());
    if (!m->dropped.isEmpty())
        frames += tr("\nLeft out (matched no other frame): %1").arg(m->dropped);
    framesLabel->setText(frames);

    /* Auto's pick and the projections that cannot show these frames. */
    const PanoMerge::Plan p = PanoMerge::MakePlan(*m, PanoMerge::Settings());
    projCombo->setItemText(0, tr("Auto (%1)").arg(Pano::ProjectionName(p.projection)));
    projCombo->setItemData(0, p.autoWhy, Qt::ToolTipRole);
    if (auto *model = qobject_cast<QStandardItemModel *>(projCombo->model())) {
        for (int i = 0; i < 3; ++i) {
            const bool ok = p.feasible[i].isEmpty();
            model->item(i + 1)->setEnabled(ok);
            model->item(i + 1)->setToolTip(ok ? QString() : p.feasible[i]);
            if (!ok && projCombo->currentIndex() == i + 1) projCombo->setCurrentIndex(0);
        }
    }
    requestPreview();
}

void PanoMergeDlg::updateFormats(bool sceneData)
{
    auto *fm = qobject_cast<QStandardItemModel *>(formatCombo->model());
    if (!fm) return;
    for (int i = 0; i < formatCombo->count(); ++i) {
        const QString key = formatCombo->itemData(i).toString();
        QString why = formatUnwritable.value(i);
        if (why.isEmpty() && !sceneData && (key == "dng" || key == "jxl"))
            why = tr("Needs raw frames: these are JPEG, TIFF or PNG files, whose own tone "
                     "curve a %1 would apply a second time. Choose TIFF, PNG or JPEG.")
                      .arg(key == "dng" ? "DNG" : "JPEG XL");
        fm->item(i)->setEnabled(why.isEmpty());
        /* The note under the combo is the current item's tooltip: what the format keeps,
           or why it cannot be chosen. */
        formatCombo->setItemData(i, why.isEmpty() ? formatNotes.value(i) : why,
                                 Qt::ToolTipRole);
    }
    if (!(fm->item(formatCombo->currentIndex())->flags() & Qt::ItemIsEnabled)) {
        for (int i = 0; i < formatCombo->count(); ++i)
            if (fm->item(i)->flags() & Qt::ItemIsEnabled) {
                formatCombo->setCurrentIndex(i);
                break;
            }
    }
}

PanoMerge::Settings PanoMergeDlg::settings() const
{
    PanoMerge::Settings s;
    s.projection = projCombo->currentIndex() - 1;
    s.boundaryWarp = warpSlider->value();
    s.autoCrop = cropChk->isChecked();
    s.fillEdges = fillChk->isChecked();
    s.autoSettings = autoChk->isChecked();
    s.format = formatCombo->currentData().toString();
    return s;
}

void PanoMergeDlg::requestPreview()
{
    if (!analysis) return;
    if (previewer) { previewDirty = true; return; }
    startPreview();
}

void PanoMergeDlg::startPreview()
{
    previewDirty = false;
    const PanoMerge::Settings s = settings();
    const PanoMerge::Plan plan = PanoMerge::MakePlan(*analysis, s);
    planWhy = plan.ok ? QString() : plan.why;
    if (!plan.ok) {
        view->setMessage(plan.why, false);
        sizeLabel->clear();
        validate();
        return;
    }
    view->setMessage(s.fillEdges ? tr("Filling the edges...") : tr("Rendering the "
                                                                   "preview..."), true);
    setCursor(Qt::BusyCursor);
    const PanoMerge::ModelPtr m = analysis;
    const QAtomicInt *abortPtr = &abortFlag;
    previewer = QThread::create([this, m, plan, s, abortPtr]() {
        auto aborted = [abortPtr]() { return abortPtr->loadAcquire() != 0; };
        const PanoCompose::Seams seams = PanoMerge::FindSeams(*m, plan);
        PanoMerge::Preview pv;
        QString why;
        const bool ok = PanoMerge::RenderPreview(*m, plan, seams, s, PanoMerge::kPreviewEdge,
                                                 pv, aborted, why);
        QMetaObject::invokeMethod(this, [this, ok, pv, why, plan]() {
            if (ok) {
                view->setImage(pv.image, pv.crop);
                const QRect c = cropChk->isChecked() ? pv.fullCrop
                                                     : QRect(0, 0, pv.fullW, pv.fullH);
                const QLocale loc;
                QString text = tr("%1 x %2 px, %3 MP")
                                   .arg(loc.toString(c.width())).arg(loc.toString(c.height()))
                                   .arg(double(c.width()) * c.height() / 1e6, 0, 'f', 0);
                if (!plan.capped.isEmpty()) text += "\n" + plan.capped;
                if (!why.isEmpty()) text += "\n" + why;      // Fill Edges' failure
                sizeLabel->setText(text);
            }
            else view->setMessage(why.isEmpty() ? tr("The preview was stopped.")
                                                : tr("The preview failed: %1").arg(why),
                                  false);
        }, Qt::QueuedConnection);
    });
    previewer->setStackSize(8 * 1024 * 1024);
    connect(previewer, &QThread::finished, previewer, &QObject::deleteLater);
    connect(previewer, &QThread::finished, this, [this]() {
        previewer = nullptr;
        unsetCursor();
        validate();
        if (previewDirty) startPreview();
    });
    previewer->start(QThread::LowPriority);
}

QString PanoMergeDlg::outPath() const
{
    /* The format's extension, in place of any of the formats' that the name ends with. */
    QString name = nameEdit->text().trimmed();
    for (const char *e : {".dng", ".jxl", ".tif", ".tiff", ".png", ".jpg", ".jpeg"})
        if (name.endsWith(QLatin1String(e), Qt::CaseInsensitive)) {
            name.chop(int(qstrlen(e)));
            break;
        }
    if (name.isEmpty()) return QString();
    return QDir(folder).filePath(name + "." + formatCombo->currentData().toString());
}

void PanoMergeDlg::validate()
{
    /* Disabled with the reason beside it, never a popup after the fact. */
    QString why;
    const QString name = nameEdit->text().trimmed();
    if (!failure.isEmpty()) why = tr("These frames cannot be merged (see the preview).");
    else if (!analysis) why = tr("Analyzing the frames...");
    else if (!planWhy.isEmpty()) why = planWhy;
    else if (name.isEmpty() || outPath().isEmpty()) why = tr("Name the file to write.");
    else if (name.contains('/') || name.contains('\\') || name.contains(':'))
        why = tr("The name cannot contain / \\ or :");
    else if (QFileInfo::exists(outPath()))
        why = tr("%1 already exists: choose another name.")
                  .arg(QFileInfo(outPath()).fileName());
    else if (!QFileInfo(folder).isWritable())
        why = tr("The folder cannot be written to.");
    reason->setText(why);
    reason->setVisible(!why.isEmpty());
    mergeBtn->setEnabled(why.isEmpty());
}
