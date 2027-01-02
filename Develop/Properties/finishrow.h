#ifndef FINISHROW_H
#define FINISHROW_H

#include "Main/dockwidget.h"        // BarBtn
#include "Main/global.h"
#include <QHBoxLayout>
#include <QPainter>
#include <QPushButton>
#include <QWidget>
#include <functional>

/*
    HOW TO FINISH WITH THE TOOL IN HAND:

        ------------------------------------------------
                 [ Replace (Return) ] [ Cancel (Esc) ]

    EVERY PANEL OF A TOOL ENDS WITH ONE, while the tool is in hand, so that it can be
    seen that a tool is on, and how to keep what it did or drop it. The buttons do what the
    keys on them do. A button says only what is true: a brush whose strokes count as they
    are painted has no Cancel, and its Done has both keys.

    Used by ReplacePanel, MaskPanel and LayerPanel.
*/
class FinishRow : public QWidget
{
public:
    FinishRow(QWidget *parent, std::function<void()> done, std::function<void()> cancel)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        QHBoxLayout *l = new QHBoxLayout(this);
        l->setContentsMargins(0, kAbove + G::groupSeparatorWidth + kBelow, 0, 2);
        l->setSpacing(8);
        row = l;
        l->addStretch(1);
        /* Transparent on the panel's lifted background. min-width 0: the application's
           100 px minimum would set the dock's width (widgetcss.cpp). */
        const QString css =
            "QPushButton { background: transparent; min-width: 0; padding: 2px 12px; }"
            "QPushButton:hover { background: " + G::groupSeparatorColor.name() + "; }"
            "QPushButton:focus { border: 1px solid " + G::appleBlue.name() + "; }";
        auto button = [&](std::function<void()> act) {
            QPushButton *b = new QPushButton(this);
            b->setStyleSheet(css);
            b->setFocusPolicy(Qt::NoFocus);     // Return and Esc stay the tool's
            connect(b, &QPushButton::clicked, this, [act] { act(); });
            l->addWidget(b);
            return b;
        };
        doneBtn = button(std::move(done));
        cancelBtn = button(std::move(cancel));
        l->addStretch(1);
    }

    /* What the buttons say, with their keys. No cancel text = there is nothing to
       cancel. */
    void setButtons(const QString &done, const QString &doneTip,
                    const QString &cancel = QString(), const QString &cancelTip = QString())
    {
        doneBtn->setText(done);
        doneBtn->setToolTip(doneTip);
        cancelBtn->setText(cancel);
        cancelBtn->setToolTip(cancelTip);
        cancelBtn->setVisible(!cancel.isEmpty());
    }
    /* A [?] at the right end, for a tool that has none in a header. */
    void addHelp(const QString &tip, std::function<void()> act)
    {
        BarBtn *b = new BarBtn();
        b->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
        b->setIconSize(QSize(16, 16));
        b->setToolTip(tip);
        connect(b, &BarBtn::clicked, this, [act] { act(); });
        row->addWidget(b);
        row->insertSpacing(0, b->sizeHint().width() + row->spacing());  // still centered
    }
    QPushButton *doneButton() const { return doneBtn; }
    QPushButton *cancelButton() const { return cancelBtn; }

    /* "Done (Return)", as the key is called on this computer's keyboard. */
    static QString withReturn(const QString &what)
    {
        return QObject::tr("%1 (%2)").arg(what, returnKey());
    }
    static QString withCtrlReturn(const QString &what)
    {
#ifdef Q_OS_MAC
        return QObject::tr("%1 (Cmd+%2)").arg(what, returnKey());
#else
        return QObject::tr("%1 (Ctrl+%2)").arg(what, returnKey());
#endif
    }
    static QString withEsc(const QString &what)
    {
        return QObject::tr("%1 (Esc)").arg(what);
    }
    static QString withEither(const QString &what)
    {
        return QObject::tr("%1 (%2 or Esc)").arg(what, returnKey());
    }
    static QString returnKey()
    {
#ifdef Q_OS_MAC
        return QObject::tr("Return");
#else
        return QObject::tr("Enter");
#endif
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const QRect r = contentsRect();
        QPainter(this).fillRect(r.left(), r.top() + kAbove, r.width(),
                                G::groupSeparatorWidth, G::groupSeparatorColor);
    }

private:
    static constexpr int kAbove = 6, kBelow = 6;    // the line's room
    QHBoxLayout *row = nullptr;
    QPushButton *doneBtn = nullptr;
    QPushButton *cancelBtn = nullptr;
};

#endif // FINISHROW_H
