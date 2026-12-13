#include "msgbox.h"

#include <QDialogButtonBox>
#include <QPointer>
#include <QPushButton>

#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif
#include "Main/global.h"

QMessageBox::StandardButton MsgBox::question(QWidget *parent, const QString &title,
    const QString &text, QMessageBox::StandardButtons buttons,
    QMessageBox::StandardButton defaultButton)
{
    return show(parent, QMessageBox::Question, title, text, buttons, defaultButton);
}

QMessageBox::StandardButton MsgBox::information(QWidget *parent, const QString &title,
    const QString &text, QMessageBox::StandardButtons buttons,
    QMessageBox::StandardButton defaultButton)
{
    return show(parent, QMessageBox::Information, title, text, buttons, defaultButton);
}

QMessageBox::StandardButton MsgBox::warning(QWidget *parent, const QString &title,
    const QString &text, QMessageBox::StandardButtons buttons,
    QMessageBox::StandardButton defaultButton)
{
    return show(parent, QMessageBox::Warning, title, text, buttons, defaultButton);
}

QMessageBox::StandardButton MsgBox::critical(QWidget *parent, const QString &title,
    const QString &text, QMessageBox::StandardButtons buttons,
    QMessageBox::StandardButton defaultButton)
{
    return show(parent, QMessageBox::Critical, title, text, buttons, defaultButton);
}

QMessageBox::StandardButton MsgBox::show(QWidget *parent, QMessageBox::Icon icon,
    const QString &title, const QString &text, QMessageBox::StandardButtons buttons,
    QMessageBox::StandardButton defaultButton)
{
/*
    As Qt's showNewMessageBox (qmessagebox.cpp): the buttons are added one at a time so
    the default is the one asked for, or else the first with the accept role.
*/
    QMessageBox box(icon, title, text, QMessageBox::NoButton, parent);
    QDialogButtonBox *buttonBox = box.findChild<QDialogButtonBox *>();
    uint mask = QMessageBox::FirstButton;
    while (mask <= QMessageBox::LastButton) {
        const uint sb = buttons & mask;
        mask <<= 1;
        if (!sb) continue;
        QPushButton *button = box.addButton(static_cast<QMessageBox::StandardButton>(sb));
        if (box.defaultButton()) continue;
        const bool isAccept = buttonBox &&
            buttonBox->buttonRole(button) == QDialogButtonBox::AcceptRole;
        if ((defaultButton == QMessageBox::NoButton && isAccept) ||
            (defaultButton != QMessageBox::NoButton && sb == uint(defaultButton)))
            box.setDefaultButton(button);
    }
#ifdef Q_OS_WIN
    Win::setTitleBarColor(box.winId(), G::backgroundColor);
#endif
    if (box.exec() == -1) return QMessageBox::Cancel;
    return box.standardButton(box.clickedButton());
}

/*
    The InputBox functions follow Qt's (qinputdialog.cpp). The dialog is held by a
    QPointer, as Qt's QAutoPointer: a parent closing during exec() may delete it.
*/

QString InputBox::getText(QWidget *parent, const QString &title, const QString &label,
    QLineEdit::EchoMode mode, const QString &text, bool *ok, Qt::WindowFlags flags,
    Qt::InputMethodHints inputMethodHints)
{
    QPointer<QInputDialog> dlg = new QInputDialog(parent, flags);
    dlg->setWindowTitle(title);
    dlg->setLabelText(label);
    dlg->setTextValue(text);
    dlg->setTextEchoMode(mode);
    dlg->setInputMethodHints(inputMethodHints);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(dlg->winId(), G::backgroundColor);
#endif
    const int ret = dlg->exec();
    if (ok) *ok = !!ret;
    const QString result = (dlg && ret) ? dlg->textValue() : QString();
    delete dlg;
    return result;
}

QString InputBox::getItem(QWidget *parent, const QString &title, const QString &label,
    const QStringList &items, int current, bool editable, bool *ok,
    Qt::WindowFlags flags, Qt::InputMethodHints inputMethodHints)
{
    const QString text(items.value(current));
    QPointer<QInputDialog> dlg = new QInputDialog(parent, flags);
    dlg->setWindowTitle(title);
    dlg->setLabelText(label);
    dlg->setComboBoxItems(items);
    dlg->setTextValue(text);
    dlg->setComboBoxEditable(editable);
    dlg->setInputMethodHints(inputMethodHints);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(dlg->winId(), G::backgroundColor);
#endif
    const int ret = dlg->exec();
    if (ok) *ok = !!ret;
    const QString result = (dlg && ret) ? dlg->textValue() : text;
    delete dlg;
    return result;
}

int InputBox::getInt(QWidget *parent, const QString &title, const QString &label,
    int value, int minValue, int maxValue, int step, bool *ok, Qt::WindowFlags flags)
{
    QPointer<QInputDialog> dlg = new QInputDialog(parent, flags);
    dlg->setWindowTitle(title);
    dlg->setLabelText(label);
    dlg->setIntRange(minValue, maxValue);
    dlg->setIntValue(value);
    dlg->setIntStep(step);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(dlg->winId(), G::backgroundColor);
#endif
    const int ret = dlg->exec();
    if (ok) *ok = !!ret;
    const int result = (dlg && ret) ? dlg->intValue() : value;
    delete dlg;
    return result;
}

double InputBox::getDouble(QWidget *parent, const QString &title, const QString &label,
    double value, double minValue, double maxValue, int decimals, bool *ok,
    Qt::WindowFlags flags, double step)
{
    QPointer<QInputDialog> dlg = new QInputDialog(parent, flags);
    dlg->setWindowTitle(title);
    dlg->setLabelText(label);
    dlg->setDoubleDecimals(decimals);
    dlg->setDoubleRange(minValue, maxValue);
    dlg->setDoubleValue(value);
    dlg->setDoubleStep(step);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(dlg->winId(), G::backgroundColor);
#endif
    const int ret = dlg->exec();
    if (ok) *ok = !!ret;
    const double result = (dlg && ret) ? dlg->doubleValue() : value;
    delete dlg;
    return result;
}
