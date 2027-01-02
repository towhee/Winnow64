/*
    TYPING ON THE PHOTO ("Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md): whose key it is (Utilities/textentry.h), the box that takes the
    words (TextBox), the tool that shows its caret and selection on the photo (TextTool,
    through LayerTool), and where a caption goes on a photo of another shape
    (LayerTransform::onto).

    What has to hold: every key that types reaches the words, whatever shortcut is on it; a
    click puts the caret where the pointer is, however the layer is turned and scaled; and
    the caret stands beside the letters that are drawn, not where some other font would
    have them.
*/

#include <QtTest>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QRegularExpression>
#include <QShortcut>
#include <QScrollBar>
#include <QSignalSpy>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <cmath>

#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/textbox.h"
#include "Develop/Layers/texttool.h"
#include "Main/global.h"
#include "Utilities/textentry.h"

using LayerDrawing::Carets;
using LayerDrawing::Drawing;

namespace {

const QSizeF kFrame(4000, 3000);
constexpr double kZoom = 0.25;
QPointF viewOf(QPointF photo) { return photo * kZoom + QPointF(50, 20); }

ToolCanvas makeCanvas()
{
    ToolCanvas c;
    c.toView = [](QPointF n) {
        return viewOf(QPointF(n.x() * kFrame.width(), n.y() * kFrame.height()));
    };
    c.toNorm = [](QPointF v) {
        const QPointF p = (v - QPointF(50, 20)) / kZoom;
        return QPointF(p.x() / kFrame.width(), p.y() / kFrame.height());
    };
    c.frame = [] { return kFrame; };
    c.update = [] {};
    c.onPicture = [](QPointF v) {
        return QRectF(viewOf(QPointF(0, 0)), kFrame * kZoom).contains(v);
    };
    return c;
}

Drawing textOf(const QString &words, double size = 0.05)
{
    Drawing d;
    d.kind = LayerDrawing::Kind::Text;
    d.font = LayerDrawing::FirstFamily();
    d.style = LayerDrawing::StyleFor(d.font, QString());
    d.size = size;
    d.at = QPointF(0.25, 0.25);
    d.text = words;
    LayerDrawing::MakeLetters(d);
    return d;
}

PixelContent layerOf(const Drawing &d)
{
    PixelContent c = LayerTransform::freshPaint(kFrame);
    c.drawing = LayerDrawing::ToJson(d);
    return c;
}

/* A place in the text, given in ems, on screen. */
QPointF viewOf(const PixelContent &c, const Drawing &d, QPointF em)
{
    return viewOf(PixelLayer::toOriented(c, kFrame.width(), kFrame.height())
                      .map((d.at + em * d.size) * double(std::max(c.w, c.h))));
}

/* The box, the tool and a recipe, joined as DevelopProperties joins them. */
struct Session : QObject {
    QWidget window;
    TextBox box{&window};
    LayerTool tool{makeCanvas()};
    PixelContent content;
    QVector<QPointF> away, beside;              // pressed on the picture, and off it

    explicit Session(const QString &words)
    {
        auto *l = new QVBoxLayout(&window);
        l->addWidget(&box);
        window.resize(400, 200);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        content = layerOf(textOf(words));
        box.setWords(words);
        connect(&box, &TextBox::wordsEdited, this, [this](const QString &now) {
            Drawing d = drawing();
            d.text = now;
            QVERIFY(LayerDrawing::MakeLetters(d));
            content.drawing = LayerDrawing::ToJson(d);
            tool.setContent(content);
        });
        connect(&box, &TextBox::caretMoved, tool.textTool(), &TextTool::setCaret);
        connect(tool.textTool(), &TextTool::caretWanted, this, [this](int a, int p) {
            box.setCaret(a, p);
            box.type();
        });
        connect(tool.textTool(), &TextTool::wordWanted, &box, &TextBox::selectWord);
        connect(tool.textTool(), &TextTool::pressedAway, this,
                [this](QPointF photo, bool on) { (on ? away : beside) << photo; });
        tool.begin(LayerTool::Text, content);
        box.type();
    }
    Drawing drawing() const { return *LayerDrawing::Read(content.drawing); }
    QPointF at(int position) const
    {
        const Drawing d = drawing();
        const Carets c = LayerDrawing::CaretsOf(d);
        return viewOf(content, d, QPointF(c.xOf(position), c.rowOf(position)->y - 0.3));
    }
    QString selected() const { return box.textCursor().selectedText(); }
};

struct Bound { int key; Qt::KeyboardModifiers mods; QString name; };

/* Every key Develop has a use for, from the table itself. */
QVector<Bound> developKeys()
{
    QFile f(QStringLiteral(WINNOW_SOURCE_DIR "/Main/menusandactions.cpp"));
    if (!f.open(QIODevice::ReadOnly)) return {};
    static const QRegularExpression line(
        R"(\n\s*bind\(\w+,\s*Qt::Key_(\w+)(?:,\s*([^)]+))?\);)");
    const QMetaEnum keys = QMetaEnum::fromType<Qt::Key>();
    QVector<Bound> out;
    auto it = line.globalMatch(QString::fromUtf8(f.readAll()));
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        Bound b;
        b.key = keys.keyToValue(("Key_" + m.captured(1)).toLatin1().constData());
        const QString mods = m.captured(2);
        if (mods.contains("cmd")) b.mods |= Qt::ControlModifier;
        if (mods.contains("ShiftModifier")) b.mods |= Qt::ShiftModifier;
        if (mods.contains("AltModifier")) b.mods |= Qt::AltModifier;
        b.name = QKeySequence(QKeyCombination(b.mods, Qt::Key(b.key))).toString();
        out << b;
    }
    return out;
}

} // namespace

class TstTextTool : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void lettersBelongToTextFields();
    void aSliderDoesNotPassDeleteOn();
    void everyDevelopKeyIsTyped_data();
    void everyDevelopKeyIsTyped();
    void charactersWithModifiersAreTyped();
    void keysThatAreNotTyping();
    void arrowsStayInTheBox();
    void theBoxHasItsOwnUndo();
    void theBoxGrowsToThreeLines();
    void wordsSetFromOutsideAreNotEdits();
    void carets_data();
    void carets();
    void caretsAreBesideTheLetters();
    void alignNeedsLines_data();
    void alignNeedsLines();
    void aCaretDoesNotSplitACharacter();
    void aClickPutsTheCaretThere_data();
    void aClickPutsTheCaretThere();
    void aDragSelects();
    void aPressElsewhereAsks();
    void aPressOnAnotherTextIsNotTheTools();
    void theCaretIsDrawnWhereItStands();
    void theViewsKeys();
    void onAPhotoOfAnotherShape_data();
    void onAPhotoOfAnotherShape();
    void tooMuchTextIsRefused();
    void oneOfSeveral_data();
    void oneOfSeveral();
    void theHandlesSizeAndTurn();
    void aSmallTextCanStillBeClicked();
    void undoAfterAHandleIsThePhotos();
};

void TstTextTool::initTestCase()
{
    if (LayerDrawing::FirstFamily().isEmpty()) QSKIP("no fonts here");
    G::appleBlue = QColor(21, 113, 211);                        // set as the app starts
}

/* ---- Whose key ---- */

void TstTextTool::lettersBelongToTextFields()
{
    using TextEntry::takesArrows;
    using TextEntry::takesLetters;
    QLineEdit line;
    QSpinBox spin;
    QSlider slider;
    QCheckBox check;
    QComboBox list, typed;
    typed.setEditable(true);
    TextBox box;
    QTextBrowser page;
    QTextEdit rich;
    auto is = [](const QWidget *w, bool letters, bool arrows) {
        return takesLetters(w) == letters && takesArrows(w) == arrows;
    };
    QVERIFY(is(nullptr, false, false));
    QVERIFY(is(&line, true, true));
    QVERIFY(is(&spin, false, true));
    QVERIFY(is(spin.findChild<QLineEdit *>(), false, true));    // numbers
    QVERIFY(is(&slider, false, true));
    QVERIFY(is(&check, false, false));
    QVERIFY(is(&list, false, true));
    QVERIFY(is(&typed, true, true));
    QVERIFY(is(&box, true, true));
    QVERIFY(is(&rich, true, true));
    QVERIFY(is(&page, false, false));                           // only shows text
    box.setReadOnly(true);                                      // the font is missing
    QVERIFY(is(&box, false, false));
}

void TstTextTool::aSliderDoesNotPassDeleteOn()
{
    /* With a shape in hand Delete deletes the shape. What the tool does not get goes on to
       the shortcut on that key, which deletes the photo. */
    QSlider slider;
    QSpinBox spin;
    QLineEdit line;
    QPushButton button;
    QPlainTextEdit box;
    const QWidget *number = spin.findChild<QLineEdit *>();
    QVERIFY(number);
    for (const int k : {int(Qt::Key_Delete), int(Qt::Key_Backspace)}) {
        QVERIFY(!TextEntry::keepsFromTool(&slider, k));
        QVERIFY(!TextEntry::keepsFromTool(&button, k));
        QVERIFY(!TextEntry::keepsFromTool(nullptr, k));
        /* These delete a character with it. */
        for (const QWidget *w : {static_cast<const QWidget *>(&spin), number,
                                 static_cast<const QWidget *>(&line),
                                 static_cast<const QWidget *>(&box)})
            QVERIFY(TextEntry::keepsFromTool(w, k));
    }
    for (const int k : {int(Qt::Key_Left), int(Qt::Key_Return), int(Qt::Key_Escape)}) {
        QVERIFY(TextEntry::keepsFromTool(&slider, k));
        QVERIFY(TextEntry::keepsFromTool(number, k));
        QVERIFY(!TextEntry::keepsFromTool(&button, k));
    }
}

void TstTextTool::everyDevelopKeyIsTyped_data()
{
    QTest::addColumn<int>("key");
    QTest::addColumn<int>("mods");
    const QVector<Bound> all = developKeys();
    QVERIFY2(all.size() >= 25, "the table was not found");
    int types = 0;
    for (const Bound &b : all) {
        QTest::newRow(qPrintable(b.name)) << b.key << int(b.mods);
        if (!(b.mods & ~Qt::ShiftModifier)) ++types;
    }
    QVERIFY(types > 10);
    QTest::newRow("Space") << int(Qt::Key_Space) << 0;
    QTest::newRow("E") << int(Qt::Key_E) << 0;                  // leaves Develop
    QTest::newRow("[") << int(Qt::Key_BracketLeft) << 0;
    QTest::newRow("5") << int(Qt::Key_5) << 0;
    QTest::newRow("Backspace") << int(Qt::Key_Backspace) << 0;  // deletes the photo
}

/* With a shortcut on it in the same window, as Winnow's own are. */
void TstTextTool::everyDevelopKeyIsTyped()
{
    QFETCH(int, key);
    QFETCH(int, mods);
    const auto held = Qt::KeyboardModifiers(mods);
    Session s("ab");
    QShortcut cut(QKeySequence(QKeyCombination(held, Qt::Key(key))), &s.window);
    QSignalSpy fired(&cut, &QShortcut::activated);
#ifndef Q_OS_MAC
    /* keyClick makes up a "v" for Ctrl+Alt+V. A keyboard sends no character with it, and
       one that did would be AltGr, which types (TextEntry::types). */
    if ((held & Qt::ControlModifier) && (held & Qt::AltModifier))
        QTest::sendKeyEvent(QTest::Click, &s.box, Qt::Key(key), QString(), held);
    else
#endif
    QTest::keyClick(&s.box, Qt::Key(key), held);
    const QString now = s.box.toPlainText();
    bool types = !(held & ~Qt::ShiftModifier);
#ifdef Q_OS_MAC
    types = types || !(held & Qt::ControlModifier);             // Opt types too
#endif
    if (types) {
        QCOMPARE(fired.count(), 0);
        QCOMPARE(now.size(), key == Qt::Key_Backspace ? 1 : 3);
        QCOMPARE(s.drawing().text, now);
    }
    else if (held != Qt::ControlModifier) QCOMPARE(now, QString("ab"));
}

void TstTextTool::charactersWithModifiersAreTyped()
{
    auto types = [](const char *utf8, Qt::KeyboardModifiers mods) {
        const QKeyEvent e(QEvent::KeyPress, Qt::Key_G, mods, QString::fromUtf8(utf8));
        return TextEntry::types(&e);
    };
    QVERIFY(types("g", Qt::NoModifier) && types("G", Qt::ShiftModifier));
    QVERIFY(types("7", Qt::KeypadModifier));
    QVERIFY(!types("g", Qt::ControlModifier));
    QVERIFY(!types("", Qt::NoModifier) && !types("\x1b", Qt::NoModifier));
#ifdef Q_OS_MAC
    QVERIFY(types("\xC2\xA9", Qt::AltModifier));                // Opt+G, a (c)
    QVERIFY(!types("g", Qt::ControlModifier | Qt::AltModifier));
#else
    QVERIFY(types("\xE2\x82\xAC", Qt::ControlModifier | Qt::AltModifier));  // AltGr
    QVERIFY(!types("g", Qt::AltModifier));                      // a menu's
#endif

    /* And one arrives, with a shortcut on it. */
    Session s("");
#ifdef Q_OS_MAC
    const Qt::KeyboardModifiers held = Qt::AltModifier;
#else
    const Qt::KeyboardModifiers held = Qt::ControlModifier | Qt::AltModifier;
#endif
    const QString c = QString::fromUtf8("\xC2\xA9");
    QKeyEvent over(QEvent::ShortcutOverride, Qt::Key_G, held, c);
    over.ignore();
    QApplication::sendEvent(&s.box, &over);
    QVERIFY(over.isAccepted());
    QKeyEvent press(QEvent::KeyPress, Qt::Key_G, held, c);
    QApplication::sendEvent(&s.box, &press);
    QCOMPARE(s.box.toPlainText(), c);
}

void TstTextTool::keysThatAreNotTyping()
{
    Session s("ab");
    QSignalSpy finished(&s.box, &TextBox::finished), canceled(&s.box, &TextBox::canceled),
        move(&s.box, &TextBox::moveWanted);
    QTest::keyClick(&s.box, Qt::Key_Return);
    QCOMPARE(s.box.toPlainText(), QString("ab\n"));             // a new line, not the end
    QCOMPARE(finished.count(), 0);
    QTest::keyClick(&s.box, Qt::Key_Return, Qt::ControlModifier);
    QTest::keyClick(&s.box, Qt::Key_Enter, Qt::ControlModifier | Qt::KeypadModifier);
    QCOMPARE(finished.count(), 2);
    QCOMPARE(canceled.count(), 0);
    QTest::keyClick(&s.box, Qt::Key_Escape);
    QCOMPARE(finished.count(), 2);
    QCOMPARE(canceled.count(), 1);
    QTest::keyClick(&s.box, Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(move.count(), 1);
    QCOMPARE(s.box.toPlainText(), QString("ab\n"));
}

void TstTextTool::arrowsStayInTheBox()
{
    /* An arrow that has nowhere to go would step to the next photo. */
    struct Parent : QWidget {
        int keys = 0;
        void keyPressEvent(QKeyEvent *) override { ++keys; }
    } window;
    auto *l = new QVBoxLayout(&window);
    TextBox box;
    l->addWidget(&box);
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    box.setWords("a");
    box.type();
    for (int k : {Qt::Key_Down, Qt::Key_Up, Qt::Key_Right, Qt::Key_Left, Qt::Key_Left,
                  Qt::Key_PageDown, Qt::Key_Home, Qt::Key_End})
        QTest::keyClick(&box, Qt::Key(k));
    QCOMPARE(window.keys, 0);
}

void TstTextTool::theBoxGrowsToThreeLines()
{
    Session s("Heron");
    auto fits = [&s](int lines) {
        QCoreApplication::processEvents();
        /* All of them in view, from the first, and no bar that takes room. */
        return s.box.height() == s.box.heightOf(lines) &&
               s.box.verticalScrollBar()->value() == 0 &&
               !s.box.verticalScrollBar()->isVisible() &&
               s.box.verticalScrollBar()->maximum() == 0;
    };
    QVERIFY(fits(1));
    const int one = s.box.height();
    QTest::keyClick(&s.box, Qt::Key_Return);
    QVERIFY(fits(2));
    QTest::keyClicks(&s.box, "a");
    QTest::keyClick(&s.box, Qt::Key_Return);
    QVERIFY(fits(3));
    const int three = s.box.height();
    QVERIFY(three > one * 2);
    /* The fourth is scrolled to. */
    QTest::keyClick(&s.box, Qt::Key_Return);
    QCoreApplication::processEvents();
    QCOMPARE(s.box.height(), three);
    QVERIFY(s.box.verticalScrollBar()->maximum() > 0);
    QVERIFY(s.box.viewport()->rect().contains(s.box.cursorRect().center()));
    for (int i = 0; i < 3; ++i) QTest::keyClick(&s.box, Qt::Key_Backspace);
    QVERIFY(fits(2));

    /* Words that wrap count as Return does, and a wider panel takes the lines back. */
    s.box.setWords("Great Blue Heron at the mouth of the river in December");
    QCoreApplication::processEvents();
    const int wide = s.box.height();
    s.window.resize(200, 200);
    QCoreApplication::processEvents();
    QVERIFY(s.box.height() > wide);
    s.window.resize(900, 200);
    QVERIFY(fits(1));
    s.box.setWords("");
    QVERIFY(fits(1));

    /* Lines that are not as high as the font's own (an emoji is higher on a Mac, and can
       be lower elsewhere) are still all in view. */
    s.box.setWords(QString::fromUtf8("\xF0\x9F\xA6\x85\n\xF0\x9F\xA6\x85\n"
                                     "\xF0\x9F\xA6\x85"));
    QCoreApplication::processEvents();
    QCOMPARE(s.box.document()->blockCount(), 3);
    QCOMPARE(s.box.verticalScrollBar()->maximum(), 0);
    for (const auto to : {QTextCursor::Start, QTextCursor::End}) {
        s.box.moveCursor(to);
        QVERIFY(s.box.viewport()->rect().contains(s.box.cursorRect()));
    }
}

void TstTextTool::theBoxHasItsOwnUndo()
{
    Session s("ab");
    QSignalSpy edited(&s.box, &TextBox::wordsEdited);
    QTest::keyClicks(&s.box, "cd");
    QCOMPARE(s.drawing().text, QString("abcd"));
    QCOMPARE(edited.count(), 2);
    s.box.undo();
    QCOMPARE(s.drawing().text, QString("ab"));
    s.box.redo();
    QCOMPARE(s.drawing().text, QString("abcd"));
    QApplication::clipboard()->setText("x\r\ny\tz");
    s.box.paste();
    QCOMPARE(s.drawing().text, QString("abcdx\ny\tz"));
}

void TstTextTool::wordsSetFromOutsideAreNotEdits()
{
    Session s("ab");
    QSignalSpy edited(&s.box, &TextBox::wordsEdited);
    s.box.setCaret(1, 1);
    s.box.setWords("ab");                                       // the same: nothing moves
    QCOMPARE(s.box.textCursor().position(), 1);
    s.box.setWords("other words");
    QCOMPARE(edited.count(), 0);
    QCOMPARE(s.box.textCursor().position(), 11);
    s.box.setCaret(-5, 99);                                     // held to what there is
    QCOMPARE(s.selected(), QString("other words"));
}

/* ---- Where the caret can stand ---- */

void TstTextTool::carets_data()
{
    QTest::addColumn<QString>("words");
    QTest::newRow("none") << "";
    QTest::newRow("one line") << "Great Blue Heron";
    QTest::newRow("lines") << "Great\nBlue Heron\n\nFraser River\n";
    QTest::newRow("spaces") << "  a  b  ";
    QTest::newRow("tab") << "a\tb";
    QTest::newRow("Hebrew") << QString::fromUtf8("\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D");
    QTest::newRow("both ways")
        << QString::fromUtf8("ab \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D cd");
}

void TstTextTool::carets()
{
    QFETCH(QString, words);
    for (LayerDrawing::Align align : {LayerDrawing::Align::Left, LayerDrawing::Align::Center,
                                      LayerDrawing::Align::Right}) {
        Drawing d = textOf(words);
        d.align = align;
        d.spacing = 10.0;
        const Carets c = LayerDrawing::CaretsOf(d);
        QCOMPARE(int(c.rows.size()), int(words.count('\n')) + 1);
        QVERIFY(c.up > 0.5 && c.up < 3.0 && c.down > 0.0 && c.down < 2.0);
        int next = 0;
        for (size_t i = 0; i < c.rows.size(); ++i) {
            const Carets::Row &r = c.rows[i];
            QCOMPARE(r.first, next);
            QCOMPARE(r.x.size(), r.cell.size() + 1);
            QVERIFY(std::abs(r.y - double(i) * 1.2) < 1e-9);
            next = r.last() + 1;
            /* Every place on it is found again by pointing at it. Where a line turns
               round two of them may be at one point. */
            for (size_t k = 0; k < r.x.size(); ++k) {
                if (!r.stop[k]) continue;
                const int at = c.nearest(QPointF(r.x[k], r.y));
                QCOMPARE(c.rowOf(at), &r);
                QVERIFY(std::abs(c.xOf(at) - r.x[k]) < 1e-9);
            }
        }
        QCOMPARE(next, int(words.size()) + 1);
        QCOMPARE(c.nearest(QPointF(-1e6, -1e6)) <= c.rows.front().last(), true);
        QCOMPARE(c.rowOf(c.nearest(QPointF(0, 1e6))), &c.rows.back());
    }
}

void TstTextTool::caretsAreBesideTheLetters()
{
    /* Bars with gaps between them: the caret is in the gap, whatever the alignment. */
    for (LayerDrawing::Align align : {LayerDrawing::Align::Left, LayerDrawing::Align::Center,
                                      LayerDrawing::Align::Right}) {
        Drawing d = textOf("HHHH\nHH");
        d.align = align;
        d.spacing = 20.0;
        QVERIFY(LayerDrawing::MakeLetters(d));
        const Carets c = LayerDrawing::CaretsOf(d);
        size_t letter = 0;
        for (const Carets::Row &r : c.rows)
            for (size_t k = 0; k + 1 < r.x.size(); ++k, ++letter) {
                const LayerDrawing::Letters::At &at = d.letters.places[letter];
                const QRectF ink =
                    d.letters.shapes[size_t(at.shape)].box.translated(at.pos);
                QVERIFY(r.x[k] < ink.left() && ink.right() < r.x[k + 1]);
                QVERIFY(r.cell[k].first < ink.left() && ink.right() < r.cell[k].second);
            }
        QCOMPARE(letter, d.letters.places.size());
    }
}

void TstTextTool::alignNeedsLines_data()
{
    QTest::addColumn<QString>("words");
    QTest::addColumn<bool>("lines");
    QTest::newRow("one") << "Heron" << false;
    QTest::newRow("two") << "Great Blue\nHeron" << true;
    QTest::newRow("a blank one after it") << "Heron\n" << false;
    QTest::newRow("blank ones round it") << "\n  \nHeron\n \n" << false;
    QTest::newRow("a blank one between") << "Great Blue\n\nHeron" << true;
    QTest::newRow("none") << "" << false;
}

void TstTextTool::alignNeedsLines()
{
    /* What the panel goes by when it offers Align is whether it would show: whether the
       letters are other than where they were, the text as a whole staying put. */
    QFETCH(QString, words);
    QFETCH(bool, lines);
    Drawing d = textOf(words);
    QCOMPARE(LayerDrawing::HasLines(d), lines);
    if (words.isEmpty()) return;
    auto placesFor = [&d](LayerDrawing::Align align) {
        d.align = align;
        LayerDrawing::MakeLetters(d);
        QVector<double> x;
        for (const LayerDrawing::Letters::At &at : d.letters.places)
            x << at.pos.x() - d.letters.box.left();
        return x;
    };
    const QVector<double> left = placesFor(LayerDrawing::Align::Left);
    QVERIFY(!left.isEmpty());
    for (LayerDrawing::Align align : {LayerDrawing::Align::Center,
                                      LayerDrawing::Align::Right}) {
        const QVector<double> now = placesFor(align);
        QCOMPARE(now.size(), left.size());
        double most = 0.0;
        for (int i = 0; i < now.size(); ++i)
            most = std::max(most, std::abs(now.at(i) - left.at(i)));
        QCOMPARE(most > 0.01, lines);
    }
}

void TstTextTool::aCaretDoesNotSplitACharacter()
{
    /* An e and its accent typed as two; a bird is two of QString's characters. */
    const QString words = QString::fromUtf8("ae\xCC\x81" "b\xF0\x9F\x90\xA6" "c");
    const Carets c = LayerDrawing::CaretsOf(textOf(words));
    QCOMPARE(int(c.rows.size()), 1);
    const std::vector<char> stops{1, 1, 0, 1, 1, 0, 1, 1};
    QCOMPARE(c.rows[0].stop, stops);
    for (double x = -1.0; x < 6.0; x += 0.05)
        QVERIFY(stops[size_t(c.nearest(QPointF(x, 0)))]);
}

/* ---- On the photo ---- */

void TstTextTool::aClickPutsTheCaretThere_data()
{
    QTest::addColumn<double>("scale");
    QTest::addColumn<double>("turn");
    QTest::newRow("as made") << 1.0 << 0.0;
    QTest::newRow("larger") << 1.7 << 0.0;
    QTest::newRow("turned") << 1.0 << 30.0;
    QTest::newRow("both") << 0.6 << -115.0;
}

void TstTextTool::aClickPutsTheCaretThere()
{
    QFETCH(double, scale);
    QFETCH(double, turn);
    Session s("Great Blue\nHeron");
    s.content = LayerTransform::turnedTo(LayerTransform::scaledTo(s.content, scale, kFrame),
                                         turn, kFrame);
    s.tool.setContent(s.content);
    for (int position : {0, 3, 10, 11, 14, 16}) {
        s.tool.press(s.at(position), Qt::NoModifier);
        QVERIFY(s.tool.isDragging());
        s.tool.release();
        QVERIFY(!s.tool.isDragging());
        QCOMPARE(s.box.textCursor().position(), position);
        QVERIFY(!s.box.textCursor().hasSelection());
    }
    QVERIFY(s.away.isEmpty());
    QCOMPARE(s.tool.cursor().shape(), Qt::IBeamCursor);
}

void TstTextTool::aDragSelects()
{
    Session s("Great Blue\nHeron");
    s.tool.press(s.at(6), Qt::NoModifier);
    s.tool.move(s.at(8), Qt::NoModifier);
    s.tool.move(s.at(13), Qt::NoModifier);
    QCOMPARE(s.selected(), QString("Blue") + QChar::ParagraphSeparator + "He");
    s.tool.move(s.at(2), Qt::NoModifier);                       // back past the start
    QCOMPARE(s.selected(), QString("eat "));
    s.tool.move(QPointF(-500, -500), Qt::NoModifier);           // off the text
    QCOMPARE(s.selected(), QString("Great "));
    s.tool.release();
    s.tool.move(s.at(15), Qt::NoModifier);                      // only hovering
    QCOMPARE(s.selected(), QString("Great "));

    s.tool.press(s.at(3), Qt::NoModifier);
    s.tool.release();
    s.tool.press(s.at(5), Qt::ShiftModifier);
    s.tool.release();
    QCOMPARE(s.selected(), QString("at"));

    s.tool.doubleClick(s.at(8));
    QCOMPARE(s.selected(), QString("Blue"));
    QTest::keyClicks(&s.box, "Night");                          // typed over it
    QCOMPARE(s.drawing().text, QString("Great Night\nHeron"));
}

void TstTextTool::aPressElsewhereAsks()
{
    Session s("Heron");
    QSignalSpy wanted(s.tool.textTool(), &TextTool::caretWanted);
    s.tool.press(viewOf(QPointF(3000, 2500)), Qt::NoModifier);
    QCOMPARE(s.away.size(), 1);
    QVERIFY(QLineF(s.away.first(), QPointF(3000, 2500)).length() < 1e-6);
    QCOMPARE(wanted.count(), 0);
    QVERIFY(!s.tool.isDragging());
    s.tool.press(viewOf(QPointF(-40, 1500)), Qt::NoModifier);
    QCOMPARE(s.away.size(), 1);
    QCOMPARE(s.beside.size(), 1);
    /* A little off the letters is still the text. */
    s.tool.press(s.at(0) - QPointF(8, 0), Qt::NoModifier);
    QCOMPARE(s.away.size(), 1);
    QCOMPARE(wanted.count(), 1);
}

void TstTextTool::aPressOnAnotherTextIsNotTheTools()
{
    /* Another text is there: DevelopProperties selects it in the middle of the press,
       which ends the tool. The press puts no caret in it and selects no letters. */
    Session s("Heron");
    QSignalSpy wanted(s.tool.textTool(), &TextTool::caretWanted);
    Drawing other = textOf("Egret");
    other.at = QPointF(0.6, 0.6);
    const PixelContent there = layerOf(other);
    QObject::connect(s.tool.textTool(), &TextTool::pressedAway, &s, [&] {
        s.tool.end();
        s.content = there;
        s.tool.setContent(there);
    });
    const Carets c = LayerDrawing::CaretsOf(other);
    s.tool.press(viewOf(there, other, QPointF(c.xOf(1), -0.3)), Qt::NoModifier);
    QCOMPARE(s.away.size(), 1);
    QVERIFY(!s.tool.isActive() && !s.tool.isDragging());
    QCOMPARE(wanted.count(), 0);
}

void TstTextTool::theCaretIsDrawnWhereItStands()
{
    auto shown = [](const LayerTool &tool) {
        QImage i(1100, 800, QImage::Format_RGB32);
        i.fill(QColor(90, 90, 90));
        QPainter p(&i);
        const_cast<LayerTool &>(tool).paint(&p);
        return i;
    };
    /* A new text, not typed yet: a caret where it will start, before anything has the
       keys. */
    LayerTool tool(makeCanvas());
    Drawing d = textOf("");
    PixelContent c = layerOf(d);
    tool.begin(LayerTool::Text, c);
    const QPointF foot = viewOf(QPointF(1000, 1000));
    QImage i = shown(tool);
    QVERIFY(qGray(i.pixel((foot - QPointF(0, 10)).toPoint())) > 200);
    QCOMPARE(i.pixel((foot + QPointF(12, -10)).toPoint()), qRgb(90, 90, 90));
    /* No place chosen, nothing to show. */
    c.drawing.clear();
    tool.setContent(c);
    i = shown(tool);
    QCOMPARE(i.pixel((foot - QPointF(0, 10)).toPoint()), qRgb(90, 90, 90));

    /* A selection covers its letters and no others. */
    Session s("HHHHHH");
    s.box.setCaret(2, 4);
    i = shown(s.tool);
    const QPointF a = s.at(2), b = s.at(4);
    auto blue = [&i](QPointF p) {
        const QColor q = i.pixelColor(p.toPoint());
        return q.blue() > q.red() + 20;
    };
    QVERIFY(blue(a + QPointF(4, 0)) && blue((a + b) / 2) && blue(b - QPointF(4, 0)));
    QVERIFY(!blue(a - QPointF(5, 0)) && !blue(b + QPointF(5, 0)));
}

void TstTextTool::theViewsKeys()
{
    /* With the keys not in the box, only Return and Esc are the tool's: Return ends it, as
       Cmd+Return does, and Esc cancels what was typed. */
    Session s("Heron");
    QSignalSpy finished(&s.tool, &LayerTool::finished);
    auto key = [&](int k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QKeyEvent e(QEvent::KeyPress, k, mods);
        return s.tool.key(&e);
    };
    QVERIFY(!key(Qt::Key_O) && !key(Qt::Key_Left) && !key(Qt::Key_BracketLeft));
    QVERIFY(!key(Qt::Key_Return, Qt::ShiftModifier));
    QVERIFY(!s.tool.wheel(120, Qt::NoModifier));                // the view's: zoom
    QVERIFY(key(Qt::Key_Escape));
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(0).toBool(), true);
    QVERIFY(!s.tool.isActive() && !s.tool.textTool()->isActive());

    for (const Qt::KeyboardModifiers mods : {Qt::NoModifier, Qt::ControlModifier}) {
        Session again("Heron");
        QSignalSpy kept(&again.tool, &LayerTool::finished);
        QKeyEvent e(QEvent::KeyPress, Qt::Key_Return, mods);
        QVERIFY(again.tool.key(&e));
        QCOMPARE(kept.count(), 1);
        QCOMPARE(kept.first().at(0).toBool(), false);
    }
}

/* ---- Another photo ---- */

void TstTextTool::onAPhotoOfAnotherShape_data()
{
    QTest::addColumn<QPointF>("at");
    QTest::addColumn<QSizeF>("now");
    for (const auto &[name, now] : {std::pair("portrait", QSizeF(3000, 4000)),
                                    std::pair("wide", QSizeF(6000, 2000)),
                                    std::pair("small", QSizeF(1200, 1500))})
        for (const auto &[where, at] : {std::pair("top left", QPointF(0.02, 0.06)),
                                        std::pair("middle", QPointF(0.4, 0.4)),
                                        std::pair("bottom right", QPointF(0.8, 0.73))})
            QTest::addRow("%s, %s", name, where) << at << now;
}

void TstTextTool::onAPhotoOfAnotherShape()
{
    using namespace LayerTransform;
    QFETCH(QPointF, at);
    QFETCH(QSizeF, now);
    Drawing d = textOf("Heron", 0.04);
    d.at = at;
    const PixelContent c = turnedTo(layerOf(d), 5.0, kFrame);
    const QRectF was = bounds(c, kFrame);
    const PixelContent there = onto(c, kFrame, now);
    const QRectF is = bounds(there, now);

    /* As large for the photo's size, wholly on it, and as far along the free room. */
    const double from = 4000.0, to = std::max(now.width(), now.height());
    QVERIFY(std::abs(is.width() / to - was.width() / from) < 1e-6);
    QVERIFY(QRectF(QPointF(0, 0), now).contains(is));
    const double x = was.left() / (kFrame.width() - was.width());
    const double y = was.top() / (kFrame.height() - was.height());
    QVERIFY(std::abs(is.left() / (now.width() - is.width()) - x) < 1e-6);
    QVERIFY(std::abs(is.top() / (now.height() - is.height()) - y) < 1e-6);
    QCOMPARE(there.rotation, c.rotation);

    /* The same shape, whatever the size: not touched. */
    QCOMPARE(onto(c, kFrame, QSizeF(2000, 1500)), c);
    QCOMPARE(onto(c, kFrame, QSizeF()), c);

    /* One as wide as the photo is made to fit a narrow one. */
    Drawing wide = textOf("Heron", 0.04);
    wide.size *= 0.95 / LayerDrawing::Bounds(wide).width();
    wide.at = QPointF(0.02, 0.6);
    const QRectF fitted = bounds(onto(layerOf(wide), kFrame, now), now);
    QVERIFY(QRectF(QPointF(0, 0), now).contains(fitted));
}

void TstTextTool::tooMuchTextIsRefused()
{
    /* Refused, and what was there stays. */
    Drawing d = textOf("Heron");
    const QString before = LayerDrawing::ToJson(d);
    d.text = QString(int(LayerDrawing::kMostText) + 1, 'a');
    QVERIFY(!LayerDrawing::MakeLetters(d));
    d.text = QString(15000, 'M');                               // one line, too long
    QVERIFY(!LayerDrawing::MakeLetters(d));
    d.text = "Heron";
    QCOMPARE(LayerDrawing::ToJson(d), before);
}

/* ---- Several on a layer ---- */

void TstTextTool::oneOfSeveral_data()
{
    aClickPutsTheCaretThere_data();
}

void TstTextTool::oneOfSeveral()
{
    /* The tool has the second of two, on a layer that Move scaled and turned. */
    using namespace LayerTransform;
    QFETCH(double, scale);
    QFETCH(double, turn);
    Drawing first = textOf("Marsh"), second = textOf("Great Blue\nHeron", 0.04);
    first.at = QPointF(0.1, 0.1);
    second.at = QPointF(0.4, 0.4);
    PixelContent layer = freshPaint(kFrame);
    layer = turnedTo(scaledTo(layer, scale, kFrame), turn, kFrame);
    layer = *LayerItems::put(layer, 0, layerOf(first), kFrame);
    layer = *LayerItems::put(layer, 1, turnedTo(layerOf(second), 20.0, kFrame), kFrame);
    const auto had = *LayerDrawing::ReadItems(layer.drawing);
    const auto one = [&](size_t i) {
        return LayerItems::alone(layer, (*LayerDrawing::ReadItems(layer.drawing))[i], kFrame);
    };

    Session s("Great Blue\nHeron");
    s.content = one(1);
    s.tool.setContent(s.content);
    for (int position : {0, 3, 10, 11, 16}) {
        s.tool.press(s.at(position), Qt::NoModifier);
        s.tool.release();
        QCOMPARE(s.box.textCursor().position(), position);
    }
    /* A press in the other one is not in this one, and the other is there. */
    const QPointF there = bounds(one(0), kFrame).center();
    s.tool.press(viewOf(there), Qt::NoModifier);
    s.tool.release();
    QCOMPARE(s.away.size(), 1);
    QVERIFY(holds(one(0), s.away.first(), kFrame));
    QVERIFY(!holds(one(1), s.away.first(), kFrame));

    /* What is typed changes only the one, which starts where it did. */
    const QRectF was = bounds(one(1), kFrame);
    s.tool.press(s.at(16), Qt::NoModifier);
    s.tool.release();
    QTest::keyClicks(&s.box, "s");
    const auto with = LayerItems::put(layer, 1, s.content, kFrame);
    QVERIFY(with);
    layer = *with;
    const auto now = *LayerDrawing::ReadItems(layer.drawing);
    QCOMPARE(now.size(), had.size());
    QCOMPARE(now[0].json, had[0].json);
    QCOMPARE(now[1].drawing->text, QString("Great Blue\nHerons"));
    QVERIFY(std::abs(now[1].turn - had[1].turn) < 1e-5);
    const QRectF is = bounds(one(1), kFrame);
    QVERIFY(QLineF(is.topLeft(), was.topLeft()).length() < 2.0);
}

/* ---- The handles ---- */

/* The box the handles are on, on screen. */
static std::array<QPointF, 4> handlesOf(const Session &s)
{
    const Drawing d = s.drawing();
    const QRectF b = LayerDrawing::CaretsOf(d).box();
    return ToolBox::grown({viewOf(s.content, d, b.topLeft()),
                           viewOf(s.content, d, b.topRight()),
                           viewOf(s.content, d, b.bottomRight()),
                           viewOf(s.content, d, b.bottomLeft())}, ItemHandles::kOut);
}

void TstTextTool::theHandlesSizeAndTurn()
{
    Session s("Great Blue\nHeron");
    int steps = 0;
    QObject::connect(s.tool.textTool(), &TextTool::placed, &s,
                     [&](const PixelContent &c, bool done) { s.content = c; steps += done; });
    s.box.setCaret(6, 10);
    auto q = handlesOf(s);
    const double size = s.drawing().size;
    s.tool.move(q[2], Qt::NoModifier);
    QCOMPARE(s.tool.cursor().shape(), Qt::SizeFDiagCursor);
    s.tool.press(q[2], Qt::NoModifier);
    QVERIFY(s.tool.isDragging());
    s.tool.move(q[2] + (q[2] - q[0]) * 0.5, Qt::NoModifier);
    s.tool.release();
    QCOMPARE(steps, 1);
    QVERIFY(std::abs(s.drawing().size / size - 1.5) < 0.05);
    QVERIFY(QLineF(handlesOf(s)[0], q[0]).length() < 3.0);
    /* What was selected still is, and typing goes on. */
    QCOMPARE(s.selected(), QString("Blue"));
    QTest::keyClicks(&s.box, "Night");
    QCOMPARE(s.drawing().text, QString("Great Night\nHeron"));

    q = handlesOf(s);
    const QPointF knob = ToolBox::turnHandle(q), middle = (q[0] + q[2]) / 2.0;
    s.tool.press(knob, Qt::NoModifier);
    s.tool.move(middle + QPointF(300, 0), Qt::ShiftModifier);
    s.tool.release();
    QCOMPARE(steps, 2);
    QCOMPARE(s.content.rotation, 90.0);
    QVERIFY(s.away.isEmpty() && s.beside.isEmpty());
}

void TstTextTool::aSmallTextCanStillBeClicked()
{
    /* In the letters a press is the caret's, however near the handles are. */
    Session s("Heron");
    Drawing d = textOf("Heron", 0.012);                         // 12 px high on screen
    s.content = layerOf(d);
    s.tool.setContent(s.content);
    for (int position = 0; position <= 5; ++position) {
        s.tool.press(s.at(position) + QPointF(position ? -0.5 : 0.5, 0), Qt::NoModifier);
        s.tool.release();
        QCOMPARE(s.box.textCursor().position(), position);
    }
    /* A new text has none until there is a letter. */
    s.content = layerOf(textOf(""));
    s.tool.setContent(s.content);
    QCOMPARE(s.tool.textTool()->handleAt(viewOf(QPointF(1000, 1000))),
             int(ShapeEdit::None));
}

void TstTextTool::undoAfterAHandleIsThePhotos()
{
    Session s("Heron");
    auto claimed = [&s] {
        QKeyEvent e(QEvent::ShortcutOverride, Qt::Key_Z, Qt::ControlModifier, "z");
        e.ignore();
        QApplication::sendEvent(&s.box, &e);
        return e.isAccepted();
    };
    QTest::keyClicks(&s.box, "s");
    QVERIFY(claimed());
    s.box.passUndoOn();
    QVERIFY(!claimed());
    QTest::keyClicks(&s.box, "!");                              // typing has its own again
    QVERIFY(claimed());
    s.box.undo();
    QCOMPARE(s.box.toPlainText(), QString("Herons"));
    QVERIFY(!claimed());
    s.box.setWords("Egret");
    QVERIFY(claimed());
}

QTEST_MAIN(TstTextTool)
#include "tst_texttool.moc"
