#include "Develop/Samples/sampledetails.h"
#include "Develop/Samples/samplewheel.h"
#include "Main/dockwidget.h"                            // BarBtn
#include "Main/global.h"
#include "Utilities/screensampler.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif

#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QVBoxLayout>

namespace {

constexpr int kPad = 14;
constexpr int kWheel = 300;
constexpr int kMaxRows = ColorSampling::kMaxSamples;    // more, and the list scrolls
constexpr int kMinRows = 3;                             // on a low screen
constexpr char kPlaceKey[] = "Develop/sampleDetailsPlace";
constexpr char kWheelKey[] = "Develop/sampleDetailsWheel";

}   // namespace

/* ---- The rows ---- */

SampleTable::SampleTable(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    refresh();
}

int SampleTable::rowHeight() const { return fontMetrics().height() + 10; }

int SampleTable::columnWidth() const
{
    return fontMetrics().horizontalAdvance("100.0%") + 14;
}

int SampleTable::rows() const
{
    const ColorSamples *all = ColorSamples::instance();
    return all ? int(all->points().size() + all->colors().size()) : 0;
}

void SampleTable::refresh()
{
    /* The name, six numbers and the longest remark, with room between them. */
    setMinimumWidth(rowHeight() + fontMetrics().horizontalAdvance(tr("Color")) + 10
                    + 6 * columnWidth() + 24
                    + fontMetrics().horizontalAdvance(tr("Outside the crop")) + 10);
    setFixedHeight(rowHeight() * (1 + rows()));
    update();
}

void SampleTable::paintEvent(QPaintEvent *)
{
    const ColorSamples *all = ColorSamples::instance();
    if (!all) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const int rh = rowHeight();
    const int nameW = fontMetrics().horizontalAdvance(tr("Color")) + 10;
    const int col = columnWidth();
    const int numbersAt = rh + nameW, remarkAt = numbersAt + 6 * col + 24;
    int y = 0;
    auto cell = [&](int k, const QString &s) {
        p.drawText(QRect(numbersAt + k * col, y, col, rh),
                   Qt::AlignRight | Qt::AlignVCenter, s);
    };
    static const char *const kTitle[6] = {"R", "G", "B", "H", "S", "L"};
    QFont plain = font(), bold = font();
    bold.setBold(true);
    p.setFont(bold);
    p.setPen(G::textColor);
    for (int k = 0; k < 6; ++k) cell(k, kTitle[k]);
    p.setFont(plain);
    y += rh;
    auto row = [&](const QString &name, const float rgb[3], bool lit, bool dim, bool kept,
                   const QString &remark) {
        if (lit) {
            p.setPen(Qt::NoPen);
            p.setBrush(G::withAlpha(G::appleBlue, 110));
            p.drawRoundedRect(QRect(0, y, width(), rh), 3, 3);
        }
        QColor fill = ColorSamples::toColor(rgb);
        if (dim) fill.setAlpha(90);
        QPen edge(QColor(128, 128, 128), 1.0);
        if (!kept) edge.setStyle(Qt::DashLine);
        p.setPen(edge);
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(4.5, y + 4.5, rh - 9, rh - 9), 3, 3);
        p.setPen(dim && !lit ? G::disabledColor : G::textColor);
        p.drawText(QRect(rh + 2, y, nameW, rh), Qt::AlignLeft | Qt::AlignVCenter, name);
        const QStringList v = ColorSampling::valueTexts(rgb);
        for (int k = 0; k < 6; ++k) cell(k, v.at(k));
        p.drawText(QRect(remarkAt, y, width() - remarkAt, rh),
                   Qt::AlignLeft | Qt::AlignVCenter, remark);
        y += rh;
    };
    for (const ColorSample &s : all->points())
        row(QString::number(s.number), s.now,
            all->selectedKind() == ColorSamples::Point && all->selectedId() == s.number,
            !s.inFrame, true, s.inFrame ? QString() : tr("Outside the crop"));
    for (const ColorSamples::Color &c : all->colors())
        row(tr("Color"), c.rgb,
            all->selectedKind() == ColorSamples::Loose && all->selectedId() == c.id,
            false, c.keptId != 0, c.keptId ? tr("Kept") : tr("Not kept"));
}

bool SampleTable::sampleAt(int y, ColorSamples::Kind &kind, int &id) const
{
    const ColorSamples *all = ColorSamples::instance();
    const int k = y < rowHeight() ? -1 : y / rowHeight() - 1;
    if (!all || k < 0) return false;
    const int points = int(all->points().size());
    if (k >= points + all->colors().size()) return false;
    kind = k < points ? ColorSamples::Point : ColorSamples::Loose;
    id = k < points ? all->points().at(k).number : all->colors().at(k - points).id;
    return true;
}

void SampleTable::mousePressEvent(QMouseEvent *event)
{
    ColorSamples::Kind kind;
    int id;
    if (event->button() == Qt::LeftButton
        && sampleAt(int(event->position().y()), kind, id)) emit clicked(kind, id);
    else event->ignore();
}

void SampleTable::contextMenuEvent(QContextMenuEvent *event)
{
    ColorSamples::Kind kind;
    int id;
    if (!sampleAt(event->pos().y(), kind, id)) { event->ignore(); return; }
    event->accept();
    emit menuWanted(kind, id, event->globalPos());
}

/* ---- The window ---- */

SampleDetails::SampleDetails(ColorSamples *samples, QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::WindowStaysOnTopHint), samples(samples)
{
    if (G::isLogger) G::log("SampleDetails::SampleDetails");
    setObjectName("sampleDetails");
    setWindowTitle(tr("Sample Details"));
    /* macOS hides a tool window when another app comes to the front, which is just when
       its colors are being sampled. */
    setAttribute(Qt::WA_MacAlwaysShowToolWindow);
    setAttribute(Qt::WA_ShowWithoutActivating);
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(kPad, kPad, kPad, kPad);
    outer->setSpacing(10);

    hint = new QLabel(this);
    hint->setWordWrap(true);
    outer->addWidget(hint);

    auto button = [this](const QString &text, const QString &tip) {
        QPushButton *b = new QPushButton(text, this);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    const auto under = [](const QWidget *b) {
        return b->mapToGlobal(QPoint(0, b->height() + 2));
    };

    blocked = new QWidget(this);
    blocked->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *wl = new QVBoxLayout(blocked);
    wl->setContentsMargins(0, 0, 0, 0);
    wl->setSpacing(6);
    QLabel *why = new QLabel(tr("The photo can be sampled, but not other apps' windows: "
                                "macOS has not given Winnow the Screen Recording "
                                "permission. Turn Winnow on in System Settings, then "
                                "restart Winnow."), blocked);
    why->setWordWrap(true);
    QPushButton *open = button(tr("Open Settings"), tr("Open the list in System Settings "
                                                       "where Winnow can be turned on."));
    connect(open, &QPushButton::clicked, this, &SampleDetails::settingsWanted);
    wl->addWidget(why);
    wl->addWidget(open, 0, Qt::AlignLeft);
    blocked->hide();
    outer->addWidget(blocked);

    table = new SampleTable;
    scroll = new QScrollArea(this);
    scroll->setWidget(table);
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignTop);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(table->minimumWidth() + 24);        // and the scroll bar
    connect(table, &SampleTable::clicked, this, &SampleDetails::sampleClicked);
    connect(table, &SampleTable::menuWanted, this,
            [this](ColorSamples::Kind kind, int id, QPoint at) {
        this->samples->select(kind, id);
        emit rowMenuWanted(at);
    });
    outer->addWidget(scroll);

    /* What to do with the lit one. */
    QHBoxLayout *acts = new QHBoxLayout;
    acts->setSpacing(8);
    useBtn = button(tr("Use For..."), tr("Use the selected color for paint, text, shapes or "
                                         "a color change."));
    copyBtn = button(tr("Copy..."), tr("Copy the selected color, or the whole table."));
    keepBtn = button(tr("Keep Color"), tr("Keep the selected color for every photo, also "
                                          "after Winnow quits."));
    deleteBtn = button(tr("Delete"), tr("Delete the selected sample."));
    connect(useBtn, &QPushButton::clicked, this,
            [this, under] { emit useMenuWanted(under(useBtn)); });
    connect(copyBtn, &QPushButton::clicked, this,
            [this, under] { emit copyMenuWanted(under(copyBtn)); });
    connect(keepBtn, &QPushButton::clicked, this, &SampleDetails::keepClicked);
    connect(deleteBtn, &QPushButton::clicked, this, &SampleDetails::deleteClicked);
    for (QPushButton *b : {useBtn, copyBtn, keepBtn, deleteBtn}) acts->addWidget(b);
    acts->addStretch(1);
    outer->addLayout(acts);

    /* The wheel, under a line that folds it. */
    wheelHead = new QWidget(this);
    wheelHead->setAttribute(Qt::WA_TranslucentBackground);
    wheelHead->setToolTip(tr("Show or hide the color wheel"));
    wheelHead->installEventFilter(this);                // a click anywhere on the line
    QHBoxLayout *head = new QHBoxLayout(wheelHead);
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(G::decorationTitleGap);
    wheelArrow = new BarBtn();
    wheelArrow->setToolTip(tr("Show or hide the color wheel"));
    wheelArrow->setIconSize(QSize(9, 9));
    wheelArrow->setFixedSize(16, 16);
    wheelArrow->setStyleSheet(
        "QToolButton { border: none; padding: 0; background: transparent; }");
    connect(wheelArrow, &BarBtn::clicked, this, &SampleDetails::toggleWheel);
    QLabel *title = new QLabel(tr("Color Wheel"), wheelHead);
    title->setAttribute(Qt::WA_TransparentForMouseEvents);      // the line has the click
    title->setStyleSheet(G::labelCss(G::header2Color, G::strFontSize.toInt()));
    head->addWidget(wheelArrow);
    head->addWidget(title);
    head->addStretch(1);
    outer->addWidget(wheelHead);
    wheel = new SampleWheel(this);
    wheel->setFixedSize(kWheel, kWheel);
    connect(wheel, &SampleWheel::clicked, this, &SampleDetails::sampleClicked);
    outer->addWidget(wheel, 0, Qt::AlignHCenter);

    QHBoxLayout *foot = new QHBoxLayout;
    foot->setSpacing(8);
    sampleBtn = button(QString(), tr("Click the photo to leave a numbered point, or "
                                     "anywhere else on screen for a plain color.  (C)"));
    connect(sampleBtn, &QPushButton::clicked, this, &SampleDetails::samplerClicked);
    BarBtn *more = new BarBtn();
    more->setIcon(":/images/icon16/ellipsis_vertical.png", G::iconOpacity);
    more->setToolTip(tr("Clear the points, restart the lines on the wheel, and help"));
    connect(more, &BarBtn::clicked, this,
            [this, more, under] { emit moreMenuWanted(under(more)); });
    foot->addWidget(sampleBtn);
    foot->addStretch(1);
    foot->addWidget(more);
    outer->addLayout(foot);

    setArmed(false);
    showWheel(!G::settings || G::settings->value(kWheelKey, true).toBool());
    connect(samples, &ColorSamples::changed, this, &SampleDetails::refresh);
    refresh();
    adjustSize();
    if (G::settings) restoreGeometry(G::settings->value(kPlaceKey).toByteArray());
#ifdef Q_OS_WIN
    Win::setTitleBarColor(winId(), G::backgroundColor);
#endif
}

bool SampleDetails::eventFilter(QObject *obj, QEvent *event)
{
    /* The second press of a quick pair comes as a double click, and counts too. */
    if (obj == wheelHead && (event->type() == QEvent::MouseButtonPress
                             || event->type() == QEvent::MouseButtonDblClick)
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        toggleWheel();
        return true;
    }
    return QWidget::eventFilter(obj, event);
}

void SampleDetails::toggleWheel()
{
    const bool on = wheel->isHidden();
    showWheel(on);
    if (G::settings) G::settings->setValue(kWheelKey, on);
}

void SampleDetails::showWheel(bool on)
{
    if (G::isLogger) G::log("SampleDetails::showWheel", QVariant(on).toString());
    wheel->setVisible(on);
    wheelArrow->setIcon(QIcon(QPixmap(on ? ":/images/branch-open-winnow.png"
                                         : ":/images/branch-closed-winnow.png")));
    fitHeight();
}

void SampleDetails::fitHeight()
{
    if (!isVisible()) return;                           // showEvent comes here
    const QRect room = screen()->availableGeometry();
    const int title = frameGeometry().height() - height();
    const int rh = table->rowHeight();
    const auto needed = [this](int listHeight) {
        scroll->setFixedHeight(listHeight);
        layout()->invalidate();
        return layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width())
                                             : layout()->totalSizeHint().height();
    };
    int rows = qMin(table->rows(), kMaxRows);
    int h = needed(rh * (1 + rows));
    const int over = h + title - room.height();
    if (over > 0 && rows > kMinRows) {
        rows = qMax(kMinRows, rows - (over + rh - 1) / rh);
        h = needed(rh * (1 + rows));
    }
    if (h == height() && h == minimumHeight() && h == maximumHeight()) return;
    const bool grows = h > height();
    setFixedHeight(h);
    /* Grown past the foot of the screen, where the buttons are: up by as much. */
    const int below = frameGeometry().bottom() - room.bottom();
    if (grows && below > 0) move(x(), qMax(room.top(), y() - below));
}

void SampleDetails::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    /* The hint can wrap to another number of lines. */
    if (event->size().width() != event->oldSize().width()) fitHeight();
}

void SampleDetails::setArmed(bool on)
{
    sampleBtn->setText(on ? tr("Stop Sampling") : tr("Get Sample"));
    blocked->setVisible(!ScreenSampler::havePermission());
    fitHeight();
}

void SampleDetails::setWaiting(const QString &name)
{
    waiting = name;
    refresh();
}

void SampleDetails::refresh()
{
    /* Every render comes here through changed(): nothing to do for a hidden window. */
    if (!isVisible()) return;
    const bool any = !samples->points().isEmpty() || !samples->colors().isEmpty();
    const bool lit = samples->selectedKind() != ColorSamples::None;
    const ColorSamples::Color *loose = samples->selectedKind() == ColorSamples::Loose
                                           ? samples->color(samples->selectedId()) : nullptr;
    const QString text =
        !any ? tr("No samples yet. Press C, then click the photo or anywhere on screen.")
        : !waiting.isEmpty() ? tr("Click a sample to use it for: %1").arg(waiting)
        : lit ? tr("Choose what to do with the selected sample.")
              : tr("Click a sample to select it.");
    if (hint->text() != text) hint->setText(text);
    hint->setStyleSheet(G::labelCss(waiting.isEmpty() ? G::textColor : G::header2Color,
                                    G::strFontSize.toInt()));
    useBtn->setEnabled(lit);
    copyBtn->setEnabled(any);
    keepBtn->setEnabled(lit && !(loose && loose->keptId));
    deleteBtn->setEnabled(lit);
    table->refresh();
    fitHeight();
    wheel->update();
}

void SampleDetails::savePlace() const
{
    if (G::settings) G::settings->setValue(kPlaceKey, saveGeometry());
}

void SampleDetails::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    blocked->setVisible(!ScreenSampler::havePermission());
    refresh();
    emit shownChanged();
}

void SampleDetails::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    emit shownChanged();
}

void SampleDetails::closeEvent(QCloseEvent *event)
{
    savePlace();
    QWidget::closeEvent(event);
    emit closed();
}

void SampleDetails::keyPressEvent(QKeyEvent *event)
{
    /* A tool in hand has had its Esc already (MW::developShortcutIntercept). */
    if (event->key() == Qt::Key_Escape) close();
    else QWidget::keyPressEvent(event);
}
