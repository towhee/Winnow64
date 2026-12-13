#ifndef MSGBOX_H
#define MSGBOX_H

#include <QInputDialog>
#include <QMessageBox>

/*
    Drop-in replacements for Qt's static QMessageBox and QInputDialog functions, with
    the same arguments, defaults and results. Each builds the box itself so that, on
    Windows, it can hard code the title bar in the Winnow background
    (Win::setTitleBarColor) before the box is shown. Qt's static functions never hand
    out the box, so there is nowhere else to make that call.

    Use these instead of QMessageBox::question / information / warning / critical and
    QInputDialog::getText / getItem / getInt / getDouble. A QMessageBox, QInputDialog or
    other dialog built as an instance gets its own Win::setTitleBarColor call where it
    is built.
*/

class MsgBox
{
public:
    static QMessageBox::StandardButton question(QWidget *parent, const QString &title,
        const QString &text,
        QMessageBox::StandardButtons buttons = QMessageBox::Yes | QMessageBox::No,
        QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);
    static QMessageBox::StandardButton information(QWidget *parent, const QString &title,
        const QString &text,
        QMessageBox::StandardButtons buttons = QMessageBox::Ok,
        QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);
    static QMessageBox::StandardButton warning(QWidget *parent, const QString &title,
        const QString &text,
        QMessageBox::StandardButtons buttons = QMessageBox::Ok,
        QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);
    static QMessageBox::StandardButton critical(QWidget *parent, const QString &title,
        const QString &text,
        QMessageBox::StandardButtons buttons = QMessageBox::Ok,
        QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);

private:
    static QMessageBox::StandardButton show(QWidget *parent, QMessageBox::Icon icon,
        const QString &title, const QString &text,
        QMessageBox::StandardButtons buttons,
        QMessageBox::StandardButton defaultButton);
};

class InputBox
{
public:
    static QString getText(QWidget *parent, const QString &title, const QString &label,
        QLineEdit::EchoMode mode = QLineEdit::Normal, const QString &text = QString(),
        bool *ok = nullptr, Qt::WindowFlags flags = Qt::WindowFlags(),
        Qt::InputMethodHints inputMethodHints = Qt::ImhNone);
    static QString getItem(QWidget *parent, const QString &title, const QString &label,
        const QStringList &items, int current = 0, bool editable = true,
        bool *ok = nullptr, Qt::WindowFlags flags = Qt::WindowFlags(),
        Qt::InputMethodHints inputMethodHints = Qt::ImhNone);
    static int getInt(QWidget *parent, const QString &title, const QString &label,
        int value = 0, int minValue = -2147483647, int maxValue = 2147483647,
        int step = 1, bool *ok = nullptr, Qt::WindowFlags flags = Qt::WindowFlags());
    static double getDouble(QWidget *parent, const QString &title, const QString &label,
        double value = 0, double minValue = -2147483647, double maxValue = 2147483647,
        int decimals = 1, bool *ok = nullptr, Qt::WindowFlags flags = Qt::WindowFlags(),
        double step = 1);
};

#endif // MSGBOX_H
