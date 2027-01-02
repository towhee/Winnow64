#ifndef TEXTBOX_H
#define TEXTBOX_H

#include <QPlainTextEdit>

/*
    THE WORDS OF A TEXT LAYER, in the Layer panel. The user types on the photo, but this is
    the box the keys go to (TextTool only draws its caret and selection there), so input
    methods, copy and paste, dead keys and undo while typing are Qt's own on every
    platform. A half-composed Japanese word shows here and not yet on the photo.

    IT TAKES EVERY KEY THAT TYPES, ahead of the shortcuts (TextEntry::types). Three are not
    typing: Cmd+Return ends it, Esc cancels it, and Cmd+T goes on to the Move tool.

    IT IS ONE LINE HIGH, grows to three as the words fill it, whether they wrap or Return
    was pressed, and then scrolls (fitLines). The panel's layout follows it.

    UNDO IS ITS OWN while there is typing to take back. After the text was sized or turned
    on the photo it is then the photo's (passUndoOn).
*/
class TextBox : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit TextBox(QWidget *parent = nullptr);
    static constexpr int kMostLines = 3;
    int heightOf(int lines) const;                  // of plain letters

    void setWords(const QString &text);             // silent; the caret goes to the end
    void setCaret(int anchor, int position);
    void selectWord(int position);
    void type();                                    // take the keys, wherever the focus is
    void leave();                                   // ...and give them back
    void reportCaret();                             // caretMoved again
    /* What was typed is a History step now, and the text was changed on the photo after
       it: Undo takes that back, once what is typed from here on is. */
    void passUndoOn();

signals:
    void wordsEdited(const QString &text);
    /* typing = the keys come here. */
    void caretMoved(int anchor, int position, bool typing);
    void entered();                                 // clicked, or reached with Tab
    void finished();                                // what was typed is kept
    void canceled();                                // ...and is not
    void moveWanted();

protected:
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void fitLines();
    int heightFor(double text) const;
    QString words;                                  // as last set or reported
    bool setting = false;
    bool undoGoesOn = false;                        // passUndoOn, for these words
};

#endif // TEXTBOX_H
