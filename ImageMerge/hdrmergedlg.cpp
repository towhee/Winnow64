#include "ImageMerge/hdrmergedlg.h"
#include "Main/global.h"
#include "ImageFormats/Jxl/jxl.h"
#include "Utilities/htmlwindow.h"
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
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

/* A faint line under every row but the last. */
class RowLineDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(p, option, index);
        if (index.row() >= index.model()->rowCount(index.parent()) - 1) return;
        QColor line = G::textColor;
        line.setAlpha(40);
        p->save();
        p->setPen(QPen(line, 0));
        const QRect r = option.rect;
        p->drawLine(r.bottomLeft(), r.bottomRight());
        p->restore();
    }
};

} // namespace

HdrMergeDlg::HdrMergeDlg(const QList<Frame> &frames_, const QString &defaultOut,
                         bool align, HdrMergeJob::Format format, QWidget *parent)
    : QDialog(parent), frames(frames_)
{
    setWindowTitle(tr("HDR Merge"));
    setStyleSheet(G::css);
    folder = QFileInfo(defaultOut).absolutePath();

    auto *intro = new QLabel(
        tr("Merge %1 bracketed raw frames into one high dynamic range file, saved beside "
           "the first frame.").arg(frames.size()));
    intro->setWordWrap(true);

    /* The frames, with the stops each sits from the darkest by its EXIF. */
    /* Parented now, so the dialog's stylesheet font is the one measured below. */
    auto *list = new QTreeWidget(this);
    list->setRootIsDecorated(false);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setFocusPolicy(Qt::NoFocus);
    list->setHeaderLabels({tr("Frame"), tr("Exposure"), tr("EV")});
    list->headerItem()->setTextAlignment(2, Qt::AlignCenter);
    list->setItemDelegate(new RowLineDelegate(list));
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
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

    /* Sized to its contents: each column as wide as its widest cell or title, EV with
       two spaces before it (its values are right-aligned, so the gap is between them
       and the exposures), and as tall as its rows -- no empty rows below the last, and
       past kMaxRows a scroll bar. The dialog is then as wide as the table. */
    constexpr int kMaxRows = 10;
    list->ensurePolished();
    QHeaderView *header = list->header();
    header->setStretchLastSection(false);
    const int pad = list->fontMetrics().horizontalAdvance(QStringLiteral("  "));
    int tableW = 0;
    for (int c = 0; c < 3; ++c) {
        list->resizeColumnToContents(c);            // widest cell or title
        int cw = list->columnWidth(c);
        if (c == 2) cw += pad;
        header->setSectionResizeMode(c, c == 0 ? QHeaderView::Stretch : QHeaderView::Fixed);
        header->resizeSection(c, cw);
        tableW += cw;
    }
    const int rows = int(frames.size());
    const int shown = std::min(rows, kMaxRows);
    const int rowH = rows > 0 ? list->sizeHintForRow(0) : 0;
    const int frame = 2 * list->frameWidth();
    if (rows > kMaxRows) tableW += list->verticalScrollBar()->sizeHint().width();
    list->setMinimumWidth(tableW + frame);
    /* As tall as kMaxRows at least; a taller dialog shows more, never an empty row. */
    list->setMinimumHeight(header->sizeHint().height() + shown * rowH + frame);
    list->setMaximumHeight(header->sizeHint().height() + rows * rowH + frame);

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

    /* The format: DNG develops as a raw; JPEG XL is a standalone scene-linear file. */
    formatCombo = new QComboBox;
    formatCombo->addItem(tr("DNG (develops as a raw)"));
    formatCombo->addItem(tr("JPEG XL (16-bit float, white balance applied)"));
    formatCombo->setToolTip(tr(
        "DNG: linear camera data with the camera's color and white balance tags, "
        "lossless; Winnow and Lightroom develop it like any raw. "
        "JPEG XL: a standalone .jxl of 16-bit floating-point linear Rec.2020, lossless, "
        "with the as-shot white balance and exposure applied. Winnow develops it with "
        "its full range, other apps open it as an HDR image; the white balance can "
        "still be adjusted, but no longer from the camera's own data."));
    if (!Jxl::Available()) {
        if (auto *m = qobject_cast<QStandardItemModel *>(formatCombo->model())) {
            m->item(1)->setEnabled(false);
            m->item(1)->setToolTip(tr("This build of Winnow has no JPEG XL library."));
        }
        format = HdrMergeJob::Format::Dng;
    }
    formatCombo->setCurrentIndex(format == HdrMergeJob::Format::Jxl ? 1 : 0);

    nameEdit = new QLineEdit(QFileInfo(defaultOut).fileName());
    nameEdit->setToolTip(tr("Saved in %1").arg(QDir::toNativeSeparators(folder)));

    auto *form = new QFormLayout;
    /* macOS's default keeps a field at its size hint, which cut "Save as" to a
       fragment of the name: every field takes the column's width. */
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Reference:"), refCombo);
    form->addRow(QString(), alignChk);
    form->addRow(tr("Format:"), formatCombo);
    form->addRow(tr("Save as:"), nameEdit);

    reason = new QLabel;
    reason->setWordWrap(true);
    reason->setEnabled(false);

    /* The button row: how to stop a merge, left; Cancel and Merge, right. */
    /* Help, at the left of the button row (as the Panorama Merge and Window >
       Workspace dialogs have it). */
    auto *helpBtn = new QPushButton("?");
    helpBtn->setToolTip(tr("How the HDR merge works"));
    helpBtn->setStyleSheet("background-color: " + G::helpColor.name() + ";");
    helpBtn->setAutoDefault(false);
    helpBtn->setFixedWidth(helpBtn->sizeHint().height() * 2);
    connect(helpBtn, &QPushButton::clicked, this, [this]() {
        const QRect r(mapToGlobal(QPoint(0, 0)), size());
        new HtmlWindow("Winnow - HDR Merge", ":/Docs/hdrmergehelp.html", QSize(800, 700), r,
                       this);
    });
    auto *escNote = new QLabel(tr("Esc stops merge"));
    escNote->setEnabled(false);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    mergeBtn = buttons->addButton(tr("Merge"), QDialogButtonBox::AcceptRole);
    mergeBtn->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(nameEdit, &QLineEdit::textChanged, this, &HdrMergeDlg::validate);
    /* A new format swaps the name's extension, then re-checks the name. */
    connect(formatCombo, &QComboBox::currentIndexChanged, this, [this]() {
        nameEdit->setText(QFileInfo(outPath()).fileName());
        validate();
    });
    auto *buttonRow = new QHBoxLayout;
    buttonRow->addWidget(helpBtn);
    buttonRow->addSpacing(12);
    buttonRow->addWidget(escNote);
    buttonRow->addStretch(1);
    buttonRow->addWidget(buttons);

    auto *lay = new QVBoxLayout(this);
    lay->addWidget(intro);
    lay->addWidget(list, 1);
    lay->addSpacing(12);
    lay->addLayout(form);
    lay->addWidget(reason);
    lay->addStretch(0);         // what the table cannot take when the dialog is taller
    lay->addLayout(buttonRow);
    /* Resizable; 600 px wide to start, or the table's width when that is more. */
    resize(std::max(600, minimumSizeHint().width()), sizeHint().height());
    validate();

#ifdef Q_OS_WIN
    Win::setTitleBarColor(winId(), G::backgroundColor);
#endif
}

int HdrMergeDlg::reference() const { return refCombo->currentIndex() - 1; }
bool HdrMergeDlg::align() const { return alignChk->isChecked(); }

HdrMergeJob::Format HdrMergeDlg::format() const
{
    return formatCombo->currentIndex() == 1 ? HdrMergeJob::Format::Jxl
                                            : HdrMergeJob::Format::Dng;
}

QString HdrMergeDlg::outPath() const
{
    /* The format's extension, in place of either format's that the name ends with. */
    QString name = nameEdit->text().trimmed();
    if (name.endsWith(".dng", Qt::CaseInsensitive)
        || name.endsWith(".jxl", Qt::CaseInsensitive))
        name.chop(4);
    if (name.isEmpty()) return QString();
    return QDir(folder).filePath(name + "." + HdrMergeJob::Extension(format()));
}

void HdrMergeDlg::validate()
{
    /* Disabled with the reason beside it, never a popup after the fact. */
    QString why;
    const QString name = nameEdit->text().trimmed();
    if (name.isEmpty() || outPath().isEmpty()) why = tr("Name the file to write.");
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
