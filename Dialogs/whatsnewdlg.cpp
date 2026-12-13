#include "whatsnewdlg.h"
#include "Main/global.h"
#include "Utilities/appupdate.h"
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif

QString WhatsNewDlg::notesMarkdown()
{
    QFile f(":/whatsnew/whatsnew.md");
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return QString();
    return QString::fromUtf8(f.readAll()).trimmed();
}

WhatsNewDlg::WhatsNewDlg(const QString &version, bool updated, QString &css,
                         QWidget *parent)
    : QDialog(parent), css(css)
{
    setWindowTitle(updated ? "Winnow updated" : "What's new");
    setAttribute(Qt::WA_DeleteOnClose);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);

    auto *heading = new QLabel(updated ? "Winnow has been updated to " + version + "."
                                       : "What's new in Winnow " + version);
    QFont f = heading->font();
    f.setBold(true);
    heading->setFont(f);
    layout->addWidget(heading);

    auto *notes = new QTextBrowser(this);
    notes->setOpenExternalLinks(true);
    const QString md = notesMarkdown();
    if (md.isEmpty())
        notes->setPlainText("The release notes for this version are on its release page.");
    else
        notes->setMarkdown(md);
    notes->setMinimumSize(420, 220);
    layout->addWidget(notes, 1);

    auto *buttons = new QDialogButtonBox(this);
    QPushButton *page = buttons->addButton("Release page", QDialogButtonBox::ActionRole);
    QPushButton *close = buttons->addButton(QDialogButtonBox::Close);
    close->setDefault(true);
    connect(page, &QPushButton::clicked, this, [version]{
        QDesktopServices::openUrl(QUrl(AppUpdate::releasePageUrl(version)));
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    layout->addWidget(buttons);

    #ifdef Q_OS_WIN
        Win::setTitleBarColor(winId(), G::backgroundColor);
    #endif
}

void WhatsNewDlg::showEvent(QShowEvent *event)
{
    setStyleSheet(css);
    QDialog::showEvent(event);
}
