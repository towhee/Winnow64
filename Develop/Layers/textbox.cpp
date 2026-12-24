#include "Develop/Layers/textbox.h"
#include "Main/global.h"
#include "Utilities/textentry.h"
#include <QKeyEvent>
#include <QTextCursor>
#include <algorithm>

namespace {

enum class Ours { No, Finish, Move };

/* The keys that are not typing. Enter counts as Return. */
Ours OursIs(const QKeyEvent *e)
{
    const Qt::KeyboardModifiers mods = G::bareModifiers(e);
    if (e->key() == Qt::Key_Escape && mods == Qt::NoModifier) return Ours::Finish;
    if (G::isEnterKey(e) && mods == Qt::ControlModifier) return Ours::Finish;
    if (e->key() == Qt::Key_T && mods == Qt::ControlModifier) return Ours::Move;
    return Ours::No;
}

} // namespace

TextBox::TextBox(QWidget *parent) : QPlainTextEdit(parent)
{
    setTabChangesFocus(true);
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        /* Composing a character comes here too, with the words still the same. */
        const QString now = toPlainText();
        if (setting || now == words) return;
        words = now;
        emit wordsEdited(now);              // `words` may change while it is handled
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &TextBox::reportCaret);
    connect(this, &QPlainTextEdit::selectionChanged, this, &TextBox::reportCaret);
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
