#include "ImageMerge/hdrmergedlg.h"
#include "Main/global.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

HdrMergeDlg::HdrMergeDlg(const QList<Frame> &frames_, const QString &defaultOut,
                         bool align, QWidget *parent)
    : QDialog(parent), frames(frames_)
{
    setWindowTitle(tr("HDR Merge"));
    setStyleSheet(G::css);
    folder = QFileInfo(defaultOut).absolutePath();

    auto *intro = new QLabel(
        tr("Merge %1 bracketed raw frames into one high dynamic range DNG, saved beside "
           "the first frame. The DNG is linear camera data: develop it like any raw.")
            .arg(frames.size()));
    intro->setWordWrap(true);

    /* The frames, with the stops each sits from the darkest by its EXIF. */
    auto *list = new QTreeWidget;
    list->setRootIsDecorated(false);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setHeaderLabels({tr("Frame"), tr("Exposure"), tr("EV")});
    double darkest = 0.0;
    bool any = false;
    for (const Frame &f : frames)
        if (f.hasEv) { darkest = any ? std::min(darkest, f.ev) : f.ev; any = true; }
    for (const Frame &f : frames) {
        auto *item = new QTreeWidgetItem(list);
        item->setText(0, QFileInfo(f.path).fileName());
        item->setText(1, f.exposure);
        item->setText(2, f.hasEv ? QString("+%1").arg(f.ev - darkest, 0, 'f', 1)
                                 : QStringLiteral("?"));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    }
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    list->setMinimumHeight(std::min(8, int(frames.size()) + 1) * 22 + 8);

    refCombo = new QComboBox;
    refCombo->addItem(tr("Auto (the middle exposure)"));
    for (const Frame &f : frames) refCombo->addItem(QFileInfo(f.path).fileName());
    refCombo->setToolTip(tr("The frame the others are matched to: its color and "
                            "brightness are the merge's. Auto takes the middle "
                            "exposure, which clips least of the well-exposed frames."));

    alignChk = new QCheckBox(tr("Align the frames"));
    alignChk->setChecked(align);
    alignChk->setToolTip(tr("Check each frame for movement against the reference and "
                            "resample one that moved (a handheld bracket). A frame that "
                            "did not move is left untouched, so this is safe on a tripod "
                            "too; it adds about a second a frame."));

    nameEdit = new QLineEdit(QFileInfo(defaultOut).fileName());
    auto *where = new QLabel(tr("in %1").arg(QDir::toNativeSeparators(folder)));
    where->setWordWrap(true);
    where->setEnabled(false);

    auto *form = new QFormLayout;
    form->addRow(tr("Reference:"), refCombo);
    form->addRow(QString(), alignChk);
    form->addRow(tr("Save as:"), nameEdit);
    form->addRow(QString(), where);

    reason = new QLabel;
    reason->setWordWrap(true);
    reason->setEnabled(false);

    auto *note = new QLabel(tr("The merge runs in the background: its progress is in the "
                               "status bar, and Esc stops it."));
    note->setWordWrap(true);
    note->setEnabled(false);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    mergeBtn = buttons->addButton(tr("Merge"), QDialogButtonBox::AcceptRole);
    mergeBtn->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(nameEdit, &QLineEdit::textChanged, this, &HdrMergeDlg::validate);

    auto *lay = new QVBoxLayout(this);
    lay->addWidget(intro);
    lay->addWidget(list, 1);
    lay->addLayout(form);
    lay->addWidget(reason);
    lay->addWidget(note);
    lay->addWidget(buttons);
    resize(520, sizeHint().height());
    validate();

#ifdef Q_OS_WIN
    Win::setTitleBarColor(winId(), G::backgroundColor);
#endif
}

int HdrMergeDlg::reference() const { return refCombo->currentIndex() - 1; }
bool HdrMergeDlg::align() const { return alignChk->isChecked(); }

QString HdrMergeDlg::outPath() const
{
    QString name = nameEdit->text().trimmed();
    if (!name.endsWith(".dng", Qt::CaseInsensitive)) name += ".dng";
    return QDir(folder).filePath(name);
}

void HdrMergeDlg::validate()
{
    /* Disabled with the reason beside it, never a popup after the fact. */
    QString why;
    const QString name = nameEdit->text().trimmed();
    if (name.isEmpty()) why = tr("Name the file to write.");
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
