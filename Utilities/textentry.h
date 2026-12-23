#ifndef TEXTENTRY_H
#define TEXTENTRY_H

#include "Main/global.h"
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>

/*
    WHOSE KEY IS IT? In Develop a bare letter is a tool, Space pans and an arrow steps to
    the next photo, and MW's event filter takes them before the focused widget sees them.
    These say when it must not. In a header of their own so tst_texttool can ask them.
*/
namespace TextEntry {

/* A box of several lines that takes typing (the text of a text layer). One that only
   shows text does not. */
inline bool isTextBox(const QWidget *w)
{
    if (const auto *plain = qobject_cast<const QPlainTextEdit *>(w))
        return !plain->isReadOnly();
    const auto *rich = qobject_cast<const QTextEdit *>(w);
    return rich && !rich->isReadOnly();
}

/* Is a typed LETTER text here rather than a shortcut? In a search field, a text box and
   an editable combo. A spin box's internal QLineEdit is not one: it takes numbers, so a
   letter typed there is a Develop shortcut.

   A READ-ONLY combo does not qualify either, and the distinction is not academic: the
   Develop dock's rows are combos (View transform is the very first row, WB preset the
   next), a combo keeps the focus after a pick, and treating it as text entry bailed out
   of the whole arbiter -- so the next R/S/O/N/M/W/X/H/P went to the global action bound
   to that key (usually nothing) instead of the Develop one. All a read-only combo loses
   is its type-to-select-an-item search, which the mode-local keys outrank. */
inline bool takesLetters(const QWidget *w)
{
    if (!w) return false;
    if (const auto *line = qobject_cast<const QLineEdit *>(w))
        return !qobject_cast<const QAbstractSpinBox *>(line->parentWidget());
    if (const auto *combo = qobject_cast<const QComboBox *>(w)) return combo->isEditable();
    return isTextBox(w);
}

/* Does it have a use of its own for Space and the arrows? */
inline bool takesArrows(const QWidget *w)
{
    return qobject_cast<const QAbstractSlider *>(w) ||
           qobject_cast<const QAbstractSpinBox *>(w) ||
           qobject_cast<const QLineEdit *>(w) || qobject_cast<const QComboBox *>(w) ||
           isTextBox(w);
}

/* Does it keep a key that the tool on the photo has a use for? A slider keeps its arrows
   and Return, but it has no use for Delete, and passed on that key deletes the photo. */
inline bool keepsFromTool(const QWidget *w, int key)
{
    if (takesLetters(w) || qobject_cast<const QAbstractSpinBox *>(w) ||
        qobject_cast<const QLineEdit *>(w))
        return true;
    return qobject_cast<const QAbstractSlider *>(w) && key != Qt::Key_Delete &&
           key != Qt::Key_Backspace;
}

/* Does the key type something? Opt+G is a (c) on a Mac, and AltGr is Ctrl+Alt on Windows,
   and Qt's own text boxes let any shortcut on such keys have them. */
inline bool types(const QKeyEvent *e)
{
    const QString text = e->text();
    if (text.isEmpty() || !text.at(0).isPrint()) return false;
    const Qt::KeyboardModifiers mods = G::bareModifiers(e);
#ifdef Q_OS_MAC
    return !(mods & (Qt::ControlModifier | Qt::MetaModifier));
#else
    const bool ctrl = mods & Qt::ControlModifier, alt = mods & Qt::AltModifier;
    return ctrl == alt && !(mods & Qt::MetaModifier);
#endif
}

} // namespace TextEntry

#endif // TEXTENTRY_H
