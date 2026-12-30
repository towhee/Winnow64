#include "Dialogs/addnetworkdrivedlg.h"
#include "Main/global.h"
#include "Utilities/netdrives.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
enum Column { DriveCol, ComputerCol, StatusCol, SpeedCol };
enum { PathRole = Qt::UserRole + 1, HostRole, IdRole };
constexpr int kSearchMs = 6000;     // Bonjour answers in well under a second when awake
}

AddNetworkDriveDlg::AddNetworkDriveDlg(QWidget *parent) : QDialog(parent)
{
    if (G::isLogger) G::log("AddNetworkDriveDlg::AddNetworkDriveDlg");
    setWindowTitle(tr("Add Network Drive"));
    setStyleSheet(G::css);

    auto *intro = new QLabel(tr("Choose a shared folder to show in Folders, or a computer "
                                "to connect to."));
    intro->setWordWrap(true);

    tree = new QTreeWidget;
    tree->setColumnCount(4);
    tree->setHeaderLabels({tr("Drive"), tr("Computer"), tr("Status"), tr("Speed")});
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setSelectionMode(QAbstractItemView::SingleSelection);
    tree->header()->setStretchLastSection(true);

    status = new QLabel;
    status->setWordWrap(true);

    address = new QLineEdit;
    address->setPlaceholderText(tr("smb://computer/folder"));
    address->setClearButtonEnabled(true);
    address->setToolTip(tr("For a computer that is not in the list. Its name or its "
                           "number works, with or without the shared folder: "
                           "smb://nas/photos, \\\\nas\\photos or 10.0.0.5."));
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Or its address:"), address);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    addButton = buttons->addButton(tr("Connect..."), QDialogButtonBox::AcceptRole);
    addButton->setDefault(true);

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(20, 20, 20, 20);
    l->setSpacing(14);
    l->addWidget(intro);
    l->addWidget(tree, 1);
    l->addWidget(status);
    l->addLayout(form);
    l->addSpacing(6);
    l->addWidget(buttons);
    resize(820, 520);

    connect(buttons, &QDialogButtonBox::accepted, this, &AddNetworkDriveDlg::choose);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(tree, &QTreeWidget::itemSelectionChanged, this,
            &AddNetworkDriveDlg::updateButtons);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        if (it && !it->isDisabled() && address->text().trimmed().isEmpty()) choose();
    });
    connect(address, &QLineEdit::textChanged, this, &AddNetworkDriveDlg::updateButtons);

    searchTimer = new QTimer(this);
    searchTimer->setSingleShot(true);
    connect(searchTimer, &QTimer::timeout, this, [this] {
        searchedAWhile = true;
        updateStatus();
    });

    NetServers &net = NetServers::instance();
    connect(&net, &NetServers::serversChanged, this, &AddNetworkDriveDlg::refresh);
    refresh();
    net.start();
    searchTimer->start(kSearchMs);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(winId(), G::backgroundColor);
#endif
}

AddNetworkDriveDlg::~AddNetworkDriveDlg()
{
    NetServers::instance().disconnect(this);
    NetServers::instance().stop();
}

void AddNetworkDriveDlg::refresh()
{
    const QTreeWidgetItem *was = tree->currentItem();
    const QString keep = was ? was->data(0, IdRole).toString() : QString();
    tree->clear();
    NetServers &net = NetServers::instance();
    NetDrives &drives = NetDrives::instance();

    auto addRow = [this, &keep](const QStringList &text, const QString &id,
                                const QString &path, const QString &host, bool enabled) {
        auto *it = new QTreeWidgetItem(tree, text);
        it->setData(0, IdRole, id);
        it->setData(0, PathRole, path);
        it->setData(0, HostRole, host);
        it->setDisabled(!enabled);
        if (enabled && id == keep) tree->setCurrentItem(it);
    };
    // connected already, by Winnow or by the system's own file browser
    for (const NetServers::Share &s : net.shares()) {
        const NetDrives::Drive d = drives.drive(NetDrives::key(s.server, s.name));
        const bool added = !d.share.isEmpty();
        addRow({s.name, s.server, added ? tr("Already in Folders") : tr("Connected"),
                NetDrives::speedText(d.mbps, d.speed)},
               "share:" + s.path, s.path, s.host, !added);
    }
    // added, and not connected now
    for (const NetDrives::Drive &d : drives.drives()) {
        if (d.isConnected()) continue;
        addRow({d.share, d.computer, tr("Already in Folders"),
                NetDrives::speedText(d.mbps, d.speed)}, "drive:" + d.key(), {}, d.host, false);
    }
    // the computers: what they share is told after the sign-in
    for (const NetServers::Server &s : net.found())
        addRow({tr("Choose after connecting"), s.name, tr("Not connected"),
                tr("Measured once connected")}, "server:" + s.name, {}, s.host, true);

    for (int c = 0; c < SpeedCol; ++c) {
        tree->resizeColumnToContents(c);
        tree->setColumnWidth(c, qMax(tree->columnWidth(c) + 24, 150));
    }
    updateStatus();
    updateButtons();
}

void AddNetworkDriveDlg::updateStatus()
{
    const bool found = !NetServers::instance().found().isEmpty();
    if (!searchedAWhile && !found) status->setText(tr("Looking for network drives..."));
    else if (!found)
        status->setText(tr("No computers were found. A computer must be awake and sharing "
                           "files to be listed. If yours is, enter its address below."));
    else status->setText(tr("A computer that wakes up is added to the list."));
}

void AddNetworkDriveDlg::updateButtons()
{
    const QString typed = address->text().trimmed();
    if (!typed.isEmpty()) {
        const bool ok = NetDrives::parseAddress(typed, nullptr, nullptr);
        addButton->setText(tr("Connect..."));
        addButton->setEnabled(ok);
        addButton->setToolTip(ok ? QString() : tr("This is not the address of a shared "
                                                  "folder. Try smb://computer/folder."));
        return;
    }
    const QList<QTreeWidgetItem*> sel = tree->selectedItems();
    const bool any = !sel.isEmpty() && !sel.first()->isDisabled();
    const bool connected = any && !sel.first()->data(0, PathRole).toString().isEmpty();
    addButton->setText(connected ? tr("Add") : tr("Connect..."));
    addButton->setEnabled(any);
    addButton->setToolTip(any ? QString()
                              : tr("Choose a drive or a computer, or enter an address."));
}

void AddNetworkDriveDlg::choose()
{
    chosen = Choice();
    const QString typed = address->text().trimmed();
    if (!typed.isEmpty()) {
        QString host, share;
        if (!NetDrives::parseAddress(typed, &host, &share)) return;
        /*  Connected already? Then it is only added: the system refuses to connect the
            same folder twice. */
        for (const NetServers::Share &s : NetServers::instance().shares())
            if (!share.isEmpty()
                && NetDrives::key(s.server, s.name) == NetDrives::key(host, share))
                chosen.connected = s;
        chosen.server = {NetServers::serverNameOf(host), host};
        chosen.share = share;
        accept();
        return;
    }
    const QList<QTreeWidgetItem*> sel = tree->selectedItems();
    if (sel.isEmpty() || sel.first()->isDisabled()) return;
    const QTreeWidgetItem *it = sel.first();
    const QString path = it->data(0, PathRole).toString();
    if (!path.isEmpty())
        chosen.connected = {path, it->text(DriveCol), it->text(ComputerCol),
                            it->data(0, HostRole).toString()};
    else chosen.server = {it->text(ComputerCol), it->data(0, HostRole).toString()};
    accept();
}
