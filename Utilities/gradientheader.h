#ifndef GRADIENTHEADER_H
#define GRADIENTHEADER_H

#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QSettings>
#include <QLinearGradient>
#include <QPainter>
#include <QString>
#include <QWidget>

#include <functional>

#include "Main/global.h"

/*
    A titled gradient band -- the app's section header, as a widget a panel can just add
    to a layout.

    The Develop panels each paint this band themselves (TransformPanel, MaskPanel,
    SubmaskList, ScopeHeader) because each also hangs its own eye / menu /
    button row off it. A panel that wants nothing but the title has no reason to carry a
    fourth copy of the gradient, so it uses this.

    COLLAPSIBLE ON REQUEST (setCollapsible): an arrow at the left, the same
    branch-open / branch-closed glyph the History dock's section bands use, and a click
    anywhere on the band hides or shows the body. The band itself never hides, so the
    section can always be got back. The state persists under a QSettings key.

    PLAIN QWidget WITH NO _Q_OBJECT: it overrides paintEvent and mouseReleaseEvent and
    declares no signals (the collapse reports through a callback), so it needs no moc and
    can live entirely in this header.
*/
class GradientHeader : public QWidget
{
public:
    explicit GradientHeader(const QString &text, QWidget *parent = nullptr)
        : QWidget(parent)
    {
        /*  Translucent for the same reason the Develop bands are: under the app
            stylesheet a plain QWidget fills its background opaquely, which would paint
            over the gradient this draws. */
        setAttribute(Qt::WA_TranslucentBackground);
        QHBoxLayout *hb = new QHBoxLayout(this);
        hb->setContentsMargins(4, 3, G::headerBtnRightInset, 3);
        hb->setSpacing(0);
        arrow = new QLabel(this);
        arrow->setStyleSheet("QLabel { background: transparent; }");
        arrow->setFixedSize(9, 16);
        arrow->setVisible(false);
        hb->addWidget(arrow, 0, Qt::AlignVCenter);
        arrowGap = new QWidget(this);
        arrowGap->setFixedWidth(6);
        arrowGap->setAttribute(Qt::WA_TranslucentBackground);
        arrowGap->setVisible(false);
        hb->addWidget(arrowGap);
        label = new QLabel(text, this);
        label->setStyleSheet(G::labelCss(G::header2Color, G::strFontSize.toInt()));
        hb->addWidget(label);
        hb->addStretch(1);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    void setText(const QString &text) { name.clear(); label->setText(text); }

    /*  "<name> <text>", where the name is the user's and can be long: in a narrow panel
        the name is cut short, never the text, and the tooltip has all of it. */
    void setNamedText(const QString &name, const QString &text)
    {
        if (name == this->name && text == nameSuffix) return;
        this->name = name;
        nameSuffix = text;
        label->setTextFormat(Qt::PlainText);
        label->setMinimumWidth(1);          // the name does not set the panel's width
        fitName();
    }

    /*  A band under another one, as Basic and Color are under Develop's Layers bar: as
        high as those, with its arrow and caption in line with theirs (MaskPanel's). */
    void setSubHeader()
    {
        layout()->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0,
                                     G::headerBtnRightInset, G::headerCaptionTrim);
        arrowGap->setFixedWidth(G::decorationTitleGap);
        label->setStyleSheet(G::labelCss(G::scopeSubheaderColor, G::strFontSize.toInt()));
        setFixedHeight(G::propertyRowHeight());
    }

    /*  A widget at the band's right end (after the stretch), e.g. a count. */
    void addTrailingWidget(QWidget *w) { layout()->addWidget(w); }
    /*  Space between trailing widgets, e.g. G::headerBtnGap between header buttons. */
    void addTrailingSpacing(int px) { static_cast<QHBoxLayout *>(layout())->addSpacing(px); }

    /*  Make the band fold body away. The saved state (settingsKey, default open) is
        applied now; onToggled runs after every change, this first one included, for a
        caller that must also re-share space when the body goes. With no body (nullptr)
        it is the caller that shows and hides what is under the band. */
    void setCollapsible(QWidget *body, const QString &settingsKey,
                        std::function<void(bool expanded)> onToggled = {})
    {
        this->body = body;
        this->key = settingsKey;
        collapsible = true;
        this->onToggled = onToggled;
        arrow->setVisible(true);
        arrowGap->setVisible(true);
        setCursor(Qt::PointingHandCursor);
        const bool open = !(G::settings && !key.isEmpty())
                          || G::settings->value(key, true).toBool();
        setExpanded(open, false);
    }

    bool isExpanded() const { return expanded; }
    bool isCollapsible() const { return collapsible; }

    void setExpanded(bool open, bool save = true)
    {
        expanded = open;
        const QString path = open ? ":/images/branch-open-winnow.png"
                                  : ":/images/branch-closed-winnow.png";
        arrow->setPixmap(QIcon(path).pixmap(QSize(9, 9), devicePixelRatioF()));
        /*  On the arrow, not the band: a band's own tooltip says what the section is. */
        arrow->setToolTip(open ? "Click to hide this section" : "Click to show this section");
        if (body) body->setVisible(open);
        if (save && G::settings && !key.isEmpty()) G::settings->setValue(key, open);
        if (onToggled) onToggled(open);
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        if (!name.isEmpty()) fitName();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (collapsible && event->button() == Qt::LeftButton
            && rect().contains(event->position().toPoint()))
            setExpanded(!expanded);
        else QWidget::mouseReleaseEvent(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        QLinearGradient g(0, 0, 0, height());
        g.setColorAt(0, G::headerGradientTop);
        g.setColorAt(1, G::headerGradientBottom);
        p.fillRect(rect(), g);
    }

private:
    void fitName()
    {
        QString shown = nameSuffix, whole;
        if (!name.isEmpty()) {
            label->ensurePolished();
            const QFontMetrics fm = label->fontMetrics();
            const QMargins m = layout()->contentsMargins();
            const int room = width() - m.left() - m.right() - arrow->width()
                             - arrowGap->width() - fm.horizontalAdvance(' ' + nameSuffix) - 2;
            const QString fits = fm.elidedText(name, Qt::ElideRight, qMax(0, room));
            shown = fits.isEmpty() ? nameSuffix : fits + ' ' + nameSuffix;
            if (fits != name) whole = (name + ' ' + nameSuffix).toHtmlEscaped();
        }
        label->setText(shown);
        label->setToolTip(whole);
    }

    QString name;                           // setNamedText
    QString nameSuffix;
    QLabel *label = nullptr;
    QLabel *arrow = nullptr;
    QWidget *arrowGap = nullptr;
    QWidget *body = nullptr;
    QString key;
    std::function<void(bool)> onToggled;
    bool collapsible = false;
    bool expanded = true;
};

#endif // GRADIENTHEADER_H
