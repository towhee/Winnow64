#ifndef ADDNETWORKDRIVEDLG_H
#define ADDNETWORKDRIVEDLG_H

#include <QDialog>
#include "Utilities/netservers.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

/*
    ADD NETWORK DRIVE (Folders context menu): what can be added to Folders, and which one
    the user wants. The shared folders the system is already connected to come first, with
    what is known of their speed; then the computers found on the network, whose shared
    folders are not known until the user signs in. A computer that does not announce
    itself is given by its address.

    The network is searched while this dialog is open and at no other time
    (NetServers::start / stop).

    It only CHOOSES. MW::addNetworkDrive hands the choice to FSTree, which connects under
    its own popup once this has closed, so the system's sign-in window is not behind a
    modal dialog.
*/
class AddNetworkDriveDlg : public QDialog
{
    Q_OBJECT
public:
    explicit AddNetworkDriveDlg(QWidget *parent = nullptr);
    ~AddNetworkDriveDlg() override;

    struct Choice {
        NetServers::Share connected;    // path set: connected already, just add it
        NetServers::Server server;      // else connect to this computer ...
        QString share;                  // ... and this share; empty = ask
    };
    Choice choice() const { return chosen; }

private:
    void refresh();
    void updateButtons();
    void choose();
    void updateStatus();

    QTreeWidget *tree = nullptr;
    QLabel *status = nullptr;
    QLineEdit *address = nullptr;
    QPushButton *addButton = nullptr;
    QTimer *searchTimer = nullptr;
    bool searchedAWhile = false;
    Choice chosen;
};

#endif // ADDNETWORKDRIVEDLG_H
