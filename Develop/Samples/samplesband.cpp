#include "Develop/Samples/samplesband.h"
#include "Develop/Properties/developproperties.h"       // dropperIcon
#include "Develop/Samples/chipstrip.h"
#include "Main/dockwidget.h"                            // BarBtn
#include "Main/global.h"

#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

SamplesBand::SamplesBand(ColorSamples *samples, QWidget *parent)
    : QWidget(parent), samples(samples)
{
    if (G::isLogger) G::log("SamplesBand::SamplesBand");

    /* The bottom margin reserves the separator rule drawn in paintEvent. */
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, G::panelBorderHeight);
    outer->setSpacing(0);

    /* The header, as ScopesView builds its own. */
    headerBand = new QWidget(this);
    headerBand->setAttribute(Qt::WA_TranslucentBackground);
    headerBand->setCursor(Qt::PointingHandCursor);
    headerBand->setFixedHeight(G::propertyRowHeight());
    QHBoxLayout *hb = new QHBoxLayout(headerBand);
    hb->setContentsMargins(G::headerLeftInset, 0, 6, G::headerCaptionTrim);
    hb->setSpacing(0);
    collapseBtn = new BarBtn();
    collapseBtn->setToolTip(tr("Hide or show the color samples"));
    collapseBtn->setIconSize(QSize(9, 9));
    collapseBtn->setFixedSize(9, 16);
    collapseBtn->setStyleSheet(
        "QToolButton { border: none; padding: 0; background: transparent; }");
    connect(collapseBtn, &BarBtn::clicked, this, &SamplesBand::toggleExpanded);
    QLabel *title = new QLabel(tr("Samples"), headerBand);
    title->setStyleSheet(G::labelCss(G::header2Color, G::strFontSize.toInt()));
    dropBtn = new BarBtn();
    dropBtn->setIcon(DevelopProperties::dropperIcon(false));
    dropBtn->setToolTip(tr("Sample colors: click the photo to leave a numbered point, or "
                           "anywhere else on screen for a plain color.  (C)"));
    connect(dropBtn, &BarBtn::clicked, this, &SamplesBand::samplerClicked);
    menuBtn = new BarBtn();
    menuBtn->setIcon(":/images/icon16/ellipsis_vertical.png", G::iconOpacity);
    menuBtn->setToolTip(tr("Copy or clear the samples, and help"));
    connect(menuBtn, &BarBtn::clicked, this, [this] {
        emit menuRequested(menuBtn->mapToGlobal(QPoint(0, menuBtn->height())));
    });
    hb->addWidget(collapseBtn);
    hb->addSpacing(G::decorationTitleGap);
    hb->addWidget(title);
    hb->addStretch(1);
    hb->addWidget(dropBtn);
    hb->addSpacing(G::headerBtnGap);
    hb->addWidget(menuBtn);
    outer->addWidget(headerBand);
    headerBand->installEventFilter(this);

    body = new QWidget(this);
    body->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *bl = new QVBoxLayout(body);
    bl->setContentsMargins(G::headerLeftInset + 9 + G::decorationTitleGap, 8, 10, 10);
    bl->setSpacing(8);
    chips = new ChipStrip(body);
    connect(chips, &ChipStrip::clicked, this, [this](ColorSamples::Kind kind, int id) {
        this->samples->select(kind, id);
    });
    connect(chips, &ChipStrip::menuWanted, this, [this](ColorSamples::Kind kind, int id,
                                                        QPoint at) {
        this->samples->select(kind, id);
        emit sampleMenuRequested(kind, id, at);
    });
    bl->addWidget(chips);
    readout = new QLabel(body);
    readout->setWordWrap(true);
    readout->setStyleSheet(G::labelCss(G::textColor, G::strFontSize.toInt()));
    bl->addWidget(readout);

    blocked = new QWidget(body);
    blocked->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *wl = new QVBoxLayout(blocked);
    wl->setContentsMargins(0, 0, 0, 0);
    wl->setSpacing(6);
    QLabel *why = new QLabel(tr("The photo can be sampled, but not other apps' windows: "
                                "macOS has not given Winnow the Screen Recording "
                                "permission. Turn Winnow on in System Settings, then "
                                "restart Winnow."), blocked);
    why->setWordWrap(true);
    why->setStyleSheet(G::labelCss(G::textColor, G::strFontSize.toInt()));
    QPushButton *open = new QPushButton(tr("Open Settings"), blocked);
    open->setFocusPolicy(Qt::NoFocus);
    connect(open, &QPushButton::clicked, this, &SamplesBand::settingsWanted);
    wl->addWidget(why);
    wl->addWidget(open, 0, Qt::AlignLeft);
    blocked->hide();
    bl->addWidget(blocked);
    outer->addWidget(body);

    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    connect(samples, &ColorSamples::changed, this, &SamplesBand::refresh);
    setExpanded(true);
    refresh();
}

void SamplesBand::refresh()
{
    if (!expanded) return;                      // setExpanded catches up
    QVector<ChipStrip::Chip> all = ChipStrip::pointChips();
    QVector<ChipStrip::Chip> colors = ChipStrip::colorChips(false);
    if (!all.isEmpty() && !colors.isEmpty()) colors.first().apart = true;
    all += colors;
    chips->setChips(all);
    chips->setVisible(!all.isEmpty());

    float rgb[3];
    QString name;
    if (all.isEmpty())
        readout->setText(tr("Press C, then click the photo or anywhere on screen."));
    else if (samples->selectedColor(rgb, &name)) {
        int v[6];
        ColorSampling::values(rgb, v);
        readout->setText(QString("<b>%1</b>&nbsp;&nbsp; R&nbsp;%2&nbsp; G&nbsp;%3&nbsp; "
                                 "B&nbsp;%4 &nbsp;&nbsp; H&nbsp;%5&nbsp; S&nbsp;%6&nbsp; "
                                 "L&nbsp;%7")
                             .arg(name).arg(v[0]).arg(v[1]).arg(v[2]).arg(v[3]).arg(v[4])
                             .arg(v[5]));
    }
    else readout->setText(tr("Click a sample for its numbers, right-click to use it."));
}

void SamplesBand::setExpanded(bool on)
{
    expanded = on;
    body->setVisible(on);
    collapseBtn->setIcon(QIcon(QPixmap(on ? ":/images/branch-open-winnow.png"
                                          : ":/images/branch-closed-winnow.png")));
    refresh();
}

void SamplesBand::setArmed(bool on)
{
    dropBtn->setIcon(DevelopProperties::dropperIcon(on));
    dropBtn->setActive(on);
}

void SamplesBand::setScreenBlocked(bool on)
{
    blocked->setVisible(on);
}

void SamplesBand::toggleExpanded()
{
    if (G::isLogger) G::log("SamplesBand::toggleExpanded");
    setExpanded(!expanded);
    emit expandToggled(expanded);
}

bool SamplesBand::eventFilter(QObject *watched, QEvent *event)
{
    /* As ScopesView: Qt sends a double-click INSTEAD of the second press. */
    if (watched == headerBand && isEnabled()
        && (event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonDblClick)
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        toggleExpanded();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void SamplesBand::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);
    QPainter p(this);
    const QRect r = headerBand->geometry();
    p.fillRect(0, r.bottom() + 1, width(), height() - r.bottom() - 1, G::panelContentBg);
    QLinearGradient g(0, r.top(), 0, r.bottom());
    g.setColorAt(0, G::headerGradientTop);
    g.setColorAt(1, G::headerGradientBottom);
    p.fillRect(r, g);
    p.fillRect(0, height() - G::panelBorderHeight, width(), G::panelBorderHeight,
               G::panelSeparatorColor);
}

void SamplesBand::mouseDoubleClickEvent(QMouseEvent *event)
{
    event->accept();                    // or the dock takes it as undock
}

void SamplesBand::contextMenuEvent(QContextMenuEvent *event)
{
    event->accept();
    if (isEnabled()) emit menuRequested(event->globalPos());
}
