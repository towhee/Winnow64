#include "ImageMerge/panomergedlg.h"
#include "ImageMerge/panomerge.h"
#include "Main/global.h"
#include "Utilities/modelstore.h"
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

    nameEdit = new QLineEdit(QFileInfo(defaultOut).fileName());
    nameEdit->setToolTip(tr("Saved in %1").arg(QDir::toNativeSeparators(folder)));

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Projection:"), projCombo);
    form->addRow(QString(), cropChk);
    form->addRow(QString(), fillChk);
    form->addRow(QString(), autoChk);
    form->addRow(tr("Size:"), sizeLabel);
    form->addRow(tr("Save as:"), nameEdit);

    reason = new QLabel;
    reason->setWordWrap(true);
    reason->setEnabled(false);

    auto *escNote = new QLabel(tr("Esc stops merge"));
    escNote->setEnabled(false);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    mergeBtn = buttons->addButton(tr("Merge"), QDialogButtonBox::AcceptRole);
    mergeBtn->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(nameEdit, &QLineEdit::textChanged, this, &PanoMergeDlg::validate);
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

    auto *side = new QVBoxLayout;
    side->addWidget(framesLabel);
    side->addSpacing(8);
    side->addLayout(form);
    side->addWidget(reason);
    side->addStretch(1);
    auto *body = new QHBoxLayout;
    body->addWidget(view, 1);
    body->addSpacing(12);
    body->addLayout(side, 0);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->addWidget(escNote);
    buttonRow->addStretch(1);
    buttonRow->addWidget(buttons);

    auto *lay = new QVBoxLayout(this);
    lay->addLayout(body, 1);
    lay->addLayout(buttonRow);
    resize(1100, 640);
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

PanoMerge::Settings PanoMergeDlg::settings() const
{
    PanoMerge::Settings s;
    s.projection = projCombo->currentIndex() - 1;
    s.autoCrop = cropChk->isChecked();
    s.fillEdges = fillChk->isChecked();
    s.autoSettings = autoChk->isChecked();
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
    QString name = nameEdit->text().trimmed();
    if (name.endsWith(".dng", Qt::CaseInsensitive)) name.chop(4);
    if (name.isEmpty()) return QString();
    return QDir(folder).filePath(name + ".dng");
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
