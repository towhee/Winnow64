#ifndef TEXTBOX_H
#define TEXTBOX_H

#include <QPlainTextEdit>

/*
    THE WORDS OF A TEXT LAYER, in the Layer panel. The user types on the photo, but this is
    the box the keys go to (TextTool only draws its caret and selection there), so input
    methods, copy and paste, dead keys and undo while typing are Qt's own on every
    platform. A half-composed Japanese word shows here and not yet on the photo.

    IT TAKES EVERY KEY THAT TYPES, ahead of the shortcuts (TextEntry::types). Three are not
    typing: Esc and Cmd+Return end it, and Cmd+T goes on to the Move tool.
*/
class TextBox : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit TextBox(QWidget *parent = nullptr);

    void setWords(const QString &text);             // silent; the caret goes to the end
    void setCaret(int anchor, int position);
    void selectWord(int position);
    void type();                                    // take the keys, wherever the focus is
    void leave();                                   // ...and give them back
    void reportCaret();                             // caretMoved again

signals:
    void wordsEdited(const QString &text);
    /* typing = the keys come here. */
    void caretMoved(int anchor, int position, bool typing);
    void entered();                                 // clicked, or reached with Tab
    void finished();
    void moveWanted();

protected:
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    QString words;                                  // as last set or reported
    bool setting = false;
};

#endif // TEXTBOX_H
