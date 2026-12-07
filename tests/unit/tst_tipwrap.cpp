#include <QtTest>
#include <QApplication>
#include <QCursor>
#include <QLabel>
#include <QScreen>
#include <QToolTip>
#include <QWidget>
#include "Utilities/tipwrap.h"

/*
    TipWrap (Utilities/tipwrap.h) narrows every tooltip. Qt places a NEW tip at its
    unwrapped width before TipWrap sees it, and near the right edge of the screen it
    flips a long tip left of the cursor by that whole width -- running it off the
    screen, so Qt pins it to the screen's left edge. TipWrap used to keep that left
    edge, so the first long tip near the right edge (the Raw panel's, in the right dock)
    opened at the far left. The narrowed tip must sit beside the cursor.
*/
class TstTipWrap : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void longTipNearTheRightEdgeStaysBesideTheCursor();
    void shortTipIsLeftWhereQtPutIt();

private:
    static QWidget *visibleTip();
};

void TstTipWrap::initTestCase()
{
    TipWrap::install();
}

QWidget *TstTipWrap::visibleTip()
{
    for (QWidget *w : QApplication::topLevelWidgets())
        if (w->inherits("QTipLabel") && w->isVisible()) return w;
    return nullptr;
}

void TstTipWrap::longTipNearTheRightEdgeStaysBesideTheCursor()
{
    const QRect s = QGuiApplication::primaryScreen()->geometry();
    QWidget host;
    host.setGeometry(s.left() + s.width() / 2, s.top() + 100, 280, 200);
    host.show();
    /* A tip that fits the screen unwrapped (so Qt does not wrap it), but is wider than
       both the room right of the cursor and the room left of it: Qt flips it left
       and, running off the screen, pins it at the left edge. The cursor sits near the
       right edge so that the narrowed tip, whatever the font's width, cannot fit right
       of it either and must flip (Windows' font wraps narrower than the Mac's). */
    const QPoint cursor(s.left() + s.width() * 17 / 20, s.top() + 200);
    QCursor::setPos(cursor);
    const QFontMetrics fm(QToolTip::font());
    QString text;
    while (fm.horizontalAdvance(text) < cursor.x() - s.left() + 8)
        text += QStringLiteral("word ");
    text = text.trimmed();
    QVERIFY(fm.horizontalAdvance(text) < s.width() - 40);   // still fits unwrapped
    QToolTip::showText(cursor, text, &host);
    QWidget *tip = visibleTip();
    QVERIFY(tip);
    const QRect g = tip->geometry();
    qInfo("screen %d..%d, cursor x %d, tip %d..%d (%d wide)", s.left(), s.right(),
          cursor.x(), g.left(), g.right(), g.width());
    /* Wrapped: far narrower than the screen. */
    QVERIFY(g.width() < s.width() / 2);
    /* Flipped left of the cursor, against it -- not pinned to the screen's left edge. */
    QVERIFY2(g.right() < cursor.x(), "the tip should be left of the cursor");
    QVERIFY2(cursor.x() - g.right() < 20, "the tip should be beside the cursor");
    QVERIFY(s.contains(g));
    QToolTip::hideText();
}

void TstTipWrap::shortTipIsLeftWhereQtPutIt()
{
    const QRect s = QGuiApplication::primaryScreen()->geometry();
    QWidget host;
    host.setGeometry(s.left() + 50, s.top() + 100, 280, 200);
    host.show();
    const QPoint cursor(s.left() + 100, s.top() + 200);
    QCursor::setPos(cursor);
    QToolTip::showText(cursor, QStringLiteral("Short"), &host);
    QWidget *tip = visibleTip();
    QVERIFY(tip);
    qInfo("cursor %d,%d tip %d,%d", cursor.x(), cursor.y(), tip->geometry().left(),
          tip->geometry().top());
    QVERIFY2(tip->geometry().left() > cursor.x()
                 && tip->geometry().left() - cursor.x() < 20,
             "a short tip opens just right of the cursor");
    QToolTip::hideText();
}

QTEST_MAIN(TstTipWrap)
#include "tst_tipwrap.moc"
