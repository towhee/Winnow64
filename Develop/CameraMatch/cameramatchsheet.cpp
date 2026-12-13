#include "Develop/CameraMatch/cameramatchsheet.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif

#include "Develop/cameraprofilestore.h"
#include "ImageFormats/Raw/rawformat.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

namespace {

QPointer<CameraMatchSheet> g_sheet;

enum Col { ColBody, ColStyle, ColFrames, ColAction, ColResult, ColCount };

const char *kFit = "\x01" "fit";

QString ExistingText(const CameraMatch::Group &g)
{
    if (g.existing.isEmpty()) return QString();
    const QJsonObject o = CameraMatch::ReadJson(g.existing);
    QString s = o.contains("borrowedFrom")
                    ? QString("Borrowed from %1").arg(o.value("borrowedFrom").toString())
                    : QString("Fitted on %1 frames: dE %2 held out")
                          .arg(o.value("frames").toInt())
                          .arg(o.value("dEHeldOut").toDouble(), 0, 'f', 4);
    if (g.stale) s += QStringLiteral(" (fitted under an older develop: refit)");
    return s;
}

} // namespace

void CameraMatchSheet::Open(QWidget *parent, const QStringList &paths)
{
    if (!g_sheet) g_sheet = new CameraMatchSheet(parent);
    CameraMatchSheet *s = g_sheet;
    /* Raws only, each file once. */
    QStringList raws;
    for (const QString &p : paths)
        if (RawFormat::Create(QFileInfo(p).suffix().toLower()) && !raws.contains(p))
            raws << p;
    s->show();
    s->raise();
    s->activateWindow();
    if (!s->busy && raws != s->surveyed) s->startSurvey(raws);
}

CameraMatchSheet::CameraMatchSheet(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Fit Camera Look"));
    setModal(false);
    resize(860, 420);

    auto *v = new QVBoxLayout(this);
    intro = new QLabel;
    intro->setWordWrap(true);
    v->addWidget(intro);

    tree = new QTreeWidget;
    tree->setColumnCount(ColCount);
    tree->setHeaderLabels({"Body", "Style", "Frames", "Action", "Result"});
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->header()->setStretchLastSection(true);
    tree->header()->setSectionResizeMode(ColBody, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(ColStyle, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(ColFrames, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(ColAction, QHeaderView::ResizeToContents);
    v->addWidget(tree, 1);

    bar = new QProgressBar;
    bar->setTextVisible(false);
    bar->setRange(0, 1);
    bar->setValue(0);
    v->addWidget(bar);
    status = new QLabel;
    status->setWordWrap(true);
    v->addWidget(status);

    auto *h = new QHBoxLayout;
    h->addStretch(1);
    fitButton = new QPushButton(QStringLiteral("Fit"));
    fitButton->setToolTip(QStringLiteral(
        "Fit the rows set to Fit or Borrow, one after another. Each frame is developed "
        "from the raw (a few seconds each), so a group of 40 takes a few minutes."));
    stopButton = new QPushButton(QStringLiteral("Stop"));
    closeButton = new QPushButton(QStringLiteral("Close"));
    h->addWidget(fitButton);
    h->addWidget(stopButton);
    h->addWidget(closeButton);
    v->addLayout(h);

    connect(fitButton, &QPushButton::clicked, this, [this] { startFit(); });
    connect(stopButton, &QPushButton::clicked, this, [this] {
        abortFlag.storeRelaxed(1);
        status->setText(QStringLiteral("Stopping after the current step..."));
    });
    connect(closeButton, &QPushButton::clicked, this, [this] { close(); });
    setBusy(false);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(winId(), G::backgroundColor);
#endif
}

void CameraMatchSheet::closeEvent(QCloseEvent *e)
{
    /* A run keeps going with the sheet hidden; it comes back when the run ends. */
    hiddenWhileBusy = busy;
    QDialog::closeEvent(e);
}

void CameraMatchSheet::setBusy(bool b)
{
    busy = b;
    fitButton->setEnabled(!b && !groups.isEmpty());
    stopButton->setEnabled(b);
    tree->setEnabled(!b);
}

void CameraMatchSheet::setProgress(int done, int total, const QString &what)
{
    bar->setRange(0, std::max(1, total));
    bar->setValue(std::clamp(done, 0, std::max(1, total)));
    if (!what.isEmpty()) status->setText(what);
}

void CameraMatchSheet::startSurvey(const QStringList &paths)
{
    surveyed = paths;
    groups.clear();
    tree->clear();
    intro->setText(QString(
        "Camera Match fits each body's picture style from the JPEG inside its raw files, "
        "and saves it as a camera profile named \"Camera Match: <style>\". %1 raw files in "
        "view. Frames with an adaptive tone setting on (Sony DRO) are left out: that is "
        "the camera reacting to the scene, not its style.").arg(paths.size()));
    abortFlag.storeRelaxed(0);
    setBusy(true);
    status->setText(QStringLiteral("Reading picture styles..."));
    QPointer<CameraMatchSheet> self(this);
    (void)QtConcurrent::run([self, paths, this] {
        auto progress = [self](int d, int t, const QString &w) {
            QMetaObject::invokeMethod(self, [self, d, t, w] {
                if (self) self->setProgress(d, t, w.isEmpty() ? QString()
                                                              : "Reading " + w);
            }, Qt::QueuedConnection);
        };
        const auto items = CameraMatch::Survey(paths, progress,
                                               [this] { return abortFlag.loadRelaxed(); });
        const QList<CameraMatch::Group> g = CameraMatch::Groups(items);
        QMetaObject::invokeMethod(self, [self, g] {
            if (self) self->showGroups(g);
        }, Qt::QueuedConnection);
    });
}

void CameraMatchSheet::showGroups(const QList<CameraMatch::Group> &g)
{
    groups = g;
    tree->clear();
    for (int i = 0; i < groups.size(); ++i) {
        const CameraMatch::Group &gr = groups.at(i);
        auto *it = new QTreeWidgetItem(tree);
        it->setText(ColBody, gr.model);
        it->setText(ColStyle, gr.styleRead ? gr.style : QStringLiteral("(not read)"));
        QString frames = QString::number(gr.usable.size());
        if (gr.adaptiveOn) frames += QString("  (+%1 adaptive on)").arg(gr.adaptiveOn);
        it->setText(ColFrames, frames);
        it->setText(ColResult, ExistingText(gr));

        auto *combo = new QComboBox;
        const bool enough = int(gr.usable.size()) >= CameraMatch::kMinFrames;
        combo->addItem(QStringLiteral("Fit"), QString(kFit));
        const QStringList donors = gr.styleRead
            ? CameraMatch::DonorsFor(CameraMatch::StyleName(gr), gr.model) : QStringList();
        for (const QString &d : donors) {
            const QJsonObject o = CameraMatch::ReadJson(d.left(d.size() - 5) + ".dcp");
            combo->addItem(QString("Borrow from %1").arg(o.value("body").toString()), d);
        }
        combo->addItem(QStringLiteral("Skip"), QString());
        int def = combo->count() - 1;                           // Skip
        if (gr.styleRead && enough && gr.existing.isEmpty()) def = 0;
        else if (gr.styleRead && enough && gr.stale) def = 0;
        else if (gr.styleRead && !enough && !donors.isEmpty() && gr.existing.isEmpty())
            def = 1;
        combo->setCurrentIndex(def);
        QString tip;
        if (!gr.styleRead)
            tip = "This maker's picture style is not read yet, so frames of every style "
                  "would be fitted together as one look.";
        else if (!enough)
            tip = QString("A fit needs %1 frames with the adaptive setting off; %2 or "
                          "more fit better. Borrow takes another body's fit of the same "
                          "style.").arg(CameraMatch::kMinFrames).arg(CameraMatch::kGoodFrames);
        combo->setToolTip(tip);
        it->setToolTip(ColStyle, tip);
        tree->setItemWidget(it, ColAction, combo);
    }
    bar->setRange(0, 1);
    bar->setValue(0);
    status->setText(groups.isEmpty()
                        ? QStringLiteral("No raw files with a readable body in view.")
                        : QString("%1 groups. Set an action per row and press Fit.")
                              .arg(groups.size()));
    setBusy(false);
}

void CameraMatchSheet::startFit()
{
    struct Job { int row; CameraMatch::Group group; QString action; };
    QList<Job> jobs;
    for (int i = 0; i < groups.size(); ++i) {
        auto *combo = qobject_cast<QComboBox *>(tree->itemWidget(tree->topLevelItem(i),
                                                                 ColAction));
        if (!combo) continue;
        const QString a = combo->currentData().toString();
        if (a.isEmpty()) continue;
        jobs.append({i, groups.at(i), a});
        tree->topLevelItem(i)->setText(ColResult, QStringLiteral("Waiting"));
    }
    if (jobs.isEmpty()) {
        status->setText(QStringLiteral("No row is set to Fit or Borrow."));
        return;
    }
    abortFlag.storeRelaxed(0);
    setBusy(true);
    QPointer<CameraMatchSheet> self(this);
    (void)QtConcurrent::run([self, jobs, this] {
        auto aborted = [this] { return abortFlag.loadRelaxed() != 0; };
        bool stopped = false;
        for (int j = 0; j < jobs.size(); ++j) {
            const Job &job = jobs.at(j);
            const QString head = QString("%1 of %2: %3 %4. ").arg(j + 1).arg(jobs.size())
                                     .arg(job.group.model, CameraMatch::StyleName(job.group));
            auto progress = [self, head](int d, int t, const QString &w) {
                QMetaObject::invokeMethod(self, [self, head, d, t, w] {
                    if (self) self->setProgress(d, t, head + w);
                }, Qt::QueuedConnection);
            };
            const CameraMatch::Outcome o =
                job.action == QLatin1String(kFit)
                    ? CameraMatch::RunGroup(job.group, progress, aborted, &abortFlag)
                    : CameraMatch::Borrow(job.group, job.action, progress, aborted,
                                          &abortFlag);
            const int row = job.row;
            QMetaObject::invokeMethod(self, [self, row, o] {
                if (self) self->showOutcome(row, o);
            }, Qt::QueuedConnection);
            if (aborted()) { stopped = true; break; }
        }
        QMetaObject::invokeMethod(self, [self, stopped] {
            if (self) self->runEnded(stopped);
        }, Qt::QueuedConnection);
    });
}

void CameraMatchSheet::showOutcome(int row, const CameraMatch::Outcome &o)
{
    QTreeWidgetItem *it = tree->topLevelItem(row);
    if (!it) return;
    it->setText(ColResult, o.line);
    QString tip = o.line;
    if (!o.skipped.isEmpty())
        tip += QString("\n\n%1 frames not used:\n").arg(o.skipped.size()) +
               o.skipped.mid(0, 30).join('\n') + (o.skipped.size() > 30 ? "\n..." : "");
    if (o.ok)
        tip += QString("\n\nIn sample dE %1, chroma %2 (Winnow Standard %3); light left "
                       "at the corner %4 (vignetting: reported, never fitted).\n%5")
                   .arg(o.result.dEFit, 0, 'f', 4).arg(o.result.dCFit, 0, 'f', 4)
                   .arg(o.result.dCWinnow, 0, 'f', 4).arg(o.result.radialDL, 0, 'f', 4)
                   .arg(o.dcpPath);
    it->setToolTip(ColResult, tip);
}

void CameraMatchSheet::runEnded(bool stopped)
{
    setBusy(false);
    bar->setRange(0, 1);
    bar->setValue(stopped ? 0 : 1);
    status->setText(stopped ? QStringLiteral("Stopped.")
                            : QStringLiteral("Done. The profiles are in the Profile row "
                                             "for each body; hover to compare."));
    /* The new files into the Profile row, read afresh. */
    CameraProfileStore::instance().rescan();
    if (hiddenWhileBusy) {
        hiddenWhileBusy = false;
        show();
        raise();
    }
}
