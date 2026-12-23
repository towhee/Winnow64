#include "Develop/Layers/layernotice.h"
#include "Develop/Layers/layerpanel.h"          // buttonCss
#include "Main/global.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

LayerNotice::LayerNotice(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("LayerNotice::LayerNotice");
    setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 8, 10, 10);
    outer->setSpacing(8);
    label = new QLabel(this);
    label->setStyleSheet(G::labelCss(G::attentionColor));
    label->setWordWrap(true);
    outer->addWidget(label);

    QHBoxLayout *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    row->addStretch(1);
    auto button = [&](bool primary) {
        QPushButton *b = new QPushButton(this);
        b->setStyleSheet(LayerPanel::buttonCss());
        b->setFocusPolicy(Qt::NoFocus);
        /* Next tick: the answer refreshes this widget, and with it the button. */
        connect(b, &QPushButton::clicked, this, [this, primary] {
            QTimer::singleShot(0, this, [this, primary] { emit chosen(primary); });
        });
        row->addWidget(b);
        return b;
    };
    secondaryBtn = button(false);
    primaryBtn = button(true);
    outer->addLayout(row);
    hide();
}

void LayerNotice::setNotice(const QString &text, const QString &primary,
                            const QString &secondary)
{
    if (text.isEmpty()) { hide(); return; }
    label->setText(text);
    primaryBtn->setText(primary);
    primaryBtn->setVisible(!primary.isEmpty());
    secondaryBtn->setText(secondary);
    secondaryBtn->setVisible(!secondary.isEmpty());
    show();
}

void LayerNotice::setBusy(bool busy)
{
    primaryBtn->setEnabled(!busy);
    primaryBtn->setToolTip(busy ? tr("The layers are being baked.") : QString());
}

void LayerNotice::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), G::panelContentBg);
}
