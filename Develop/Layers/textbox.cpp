#include "Develop/Layers/textbox.h"
#include "Main/global.h"
#include "Utilities/textentry.h"
#include <QKeyEvent>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextLayout>
#include <algorithm>
#include <cmath>

namespace {

enum class Ours { No, Finish, Cancel, Move };

/* The keys that are not typing. Enter counts as Return. */
Ours OursIs(const QKeyEvent *e)
{
    const Qt::KeyboardModifiers mods = G::bareModifiers(e);
    if (e->key() == Qt::Key_Escape && mods == Qt::NoModifier) return Ours::Cancel;
    if (G::isEnterKey(e) && mods == Qt::ControlModifier) return Ours::Finish;
    if (e->key() == Qt::Key_T && mods == Qt::ControlModifier) return Ours::Move;
    return Ours::No;
}

} // namespace

TextBox::TextBox(QWidget *parent) : QPlainTextEdit(parent)
{
    setTabChangesFocus(true);
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        fitLines();
        /* Composing a character comes here too, with the words still the same. */
        const QString now = toPlainText();
        if (setting || now == words) return;
        words = now;
        emit wordsEdited(now);              // `words` may change while it is handled
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &TextBox::reportCaret);
    connect(this, &QPlainTextEdit::selectionChanged, this, &TextBox::reportCaret);
}

int TextBox::heightFor(double text) const
{
    /* With the border and padding there are round the page, and a pixel to spare: a line
       that is not all in view counts as one to scroll to. */
    const int round = height() - viewport()->height();
    return int(std::ceil(text + 2.0 * document()->documentMargin())) + round + 1;
}

int TextBox::heightOf(int lines) const
{
    /* Each line is laid out a whole number of pixels high. Not lineSpacing: a font can ask
       for its lines to overlap (negative leading, seen on Windows), and Qt's layout does
       not do that. */
    const QFontMetricsF fm(font());
    return heightFor(lines * std::ceil(fm.ascent() + fm.descent() +
                                       std::max(0.0, fm.leading())));
}

void TextBox::fitLines()
{
/*
    As high as its words, up to kMostLines. Asking for a paragraph's rectangle lays it
    out, and only then are its lines known: after a change of width they are not. The
    height is that of the lines themselves: one with an emoji is higher than the font says.
*/
    int lines = 0;
    double text = 0.0;
    for (QTextBlock b = document()->firstBlock(); b.isValid() && lines <= kMostLines;
         b = b.next()) {
        blockBoundingRect(b);
        const QTextLayout *laid = b.layout();
        const int shown = std::min(laid->lineCount(), kMostLines - lines);
        if (shown > 0) {
            const QTextLine last = laid->lineAt(shown - 1);
            text += last.y() + last.height();
        }
        lines += std::max(1, laid->lineCount());
    }
    /* No scroll bar while they all show: it would take room and make them wrap. */
    setVerticalScrollBarPolicy(lines > kMostLines ? Qt::ScrollBarAsNeeded
                                                  : Qt::ScrollBarAlwaysOff);
    const int high = std::max(heightFor(text), heightOf(1));
    if (minimumHeight() != high || maximumHeight() != high) setFixedHeight(high);
}

void TextBox::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    fitLines();
}

void TextBox::changeEvent(QEvent *event)
{
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        fitLines();
}

void TextBox::setWords(const QString &text)
{
    if (words == text && toPlainText() == text) return;
    setting = true;
    setPlainText(text);
    moveCursor(QTextCursor::End);
    words = toPlainText();
    setting = false;
    undoGoesOn = false;
    reportCaret();
}

void TextBox::passUndoOn()
{
    document()->clearUndoRedoStacks();
    undoGoesOn = true;
}

void TextBox::setCaret(int anchor, int position)
{
    const int most = std::max(0, document()->characterCount() - 1);
    QTextCursor c = textCursor();
    c.setPosition(qBound(0, anchor, most));
    c.setPosition(qBound(0, position, most), QTextCursor::KeepAnchor);
    setTextCursor(c);
}

void TextBox::selectWord(int position)
{
    setCaret(position, position);
    QTextCursor c = textCursor();
    c.select(QTextCursor::WordUnderCursor);
    setTextCursor(c);
}

void TextBox::type()
{
    if (!isActiveWindow()) activateWindow();        // the panel may float
    setFocus(Qt::OtherFocusReason);
    reportCaret();
}

void TextBox::leave()
{
    undoGoesOn = false;
    /* Not hasFocus: with another app in front it would have the keys again on return. */
    if (window()->focusWidget() == this) clearFocus();
}

void TextBox::reportCaret()
{
    if (setting) return;
    const QTextCursor c = textCursor();
    emit caretMoved(c.anchor(), c.position(), hasFocus() && !isReadOnly());
}

bool TextBox::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride && !isReadOnly()) {
        const auto *e = static_cast<QKeyEvent *>(event);
        if (undoGoesOn && e->matches(QKeySequence::Undo) &&
            !document()->isUndoAvailable()) {
            event->ignore();                        // Edit > Undo has it
            return true;
        }
        if (OursIs(e) != Ours::No || TextEntry::types(e)) {
            event->accept();
            return true;
        }
    }
    return QPlainTextEdit::event(event);
}

void TextBox::keyPressEvent(QKeyEvent *event)
{
    const Ours what = isReadOnly() ? Ours::No : OursIs(event);
    if (what != Ours::No) {
        event->accept();
        if (event->isAutoRepeat()) return;
        if (what == Ours::Finish) emit finished();
        else if (what == Ours::Cancel) emit canceled();
        else emit moveWanted();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
    /* Down on the last line does nothing here, and must not step to the next photo. */
    if (!isReadOnly()) event->accept();
}

void TextBox::focusInEvent(QFocusEvent *event)
{
    QPlainTextEdit::focusInEvent(event);
    switch (event->reason()) {
    case Qt::MouseFocusReason:
    case Qt::TabFocusReason:
    case Qt::BacktabFocusReason:
    case Qt::ShortcutFocusReason:
        if (!isReadOnly()) emit entered();
        break;
    default: break;
    }
    reportCaret();
}

void TextBox::focusOutEvent(QFocusEvent *event)
{
    QPlainTextEdit::focusOutEvent(event);
    reportCaret();
}
