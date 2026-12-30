#ifndef NETSERVERS_H
#define NETSERVERS_H

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QWidget;

/*
    NETWORK COMPUTERS: the file servers Finder lists under "Network" (Boson,
    MacBookProRetina, a NAS), and the shares of theirs that are connected. Which of them
    Folders shows is the user's choice (Utilities/netdrives.h).

    FINDING THEM. Finder's list is Bonjour: every Mac with File Sharing on, and most NAS
    boxes, advertise _smb._tcp on the local network. Browsed while the Add Network
    Drive dialog is open, so a computer that wakes or sleeps comes and goes in it:
      macOS    dns_sd (DNSServiceBrowse), part of the system (netservers_mac.mm)
      Windows  DnsServiceBrowse (windns.h, Windows 10 1809+), an mDNS browse of its own
      Linux    avahi-browse, when avahi-utils is installed; nothing otherwise
    This computer's own advertisement is left out. A server that is not on Bonjour (an
    old NAS, one reached by IP) still appears once one of its shares is connected:
    every connected share's server is a server.

    WHAT IS CONNECTED. shares() reads it fresh each time, from the mount table, and never
    waits for a server (the table is read as it stands):
      macOS    smbfs / afpfs / nfs / webdav mounts, at /Volumes/<share>
      Linux    cifs / smb3 / nfs mounts, and gvfs's FUSE directories under
               /run/user/<uid>/gvfs (what the file manager's "Connect" makes)
      Windows  WNetOpenEnum(RESOURCE_CONNECTED): \\server\share connections, with
               their drive letter when mapped
    Each share is attributed to a server by its host name (parseMountSource).

    CONNECTING. connect() asks the system to do it, with the system's own sign-in and
    share choice, so a password is never seen by Winnow:
      macOS    NetFSMountURLAsync with kNAUIOptionAllowUI -- the same sign-in window
               and share list Finder's "Connect As" shows; the share mounts in /Volumes
      Windows  NetShareEnum for the share list, WNetAddConnection2 with
               CONNECT_INTERACTIVE | CONNECT_PROMPT for the sign-in (the Windows
               credential dialog), a share chosen in a list when there is more than one
      Linux    gio mount (gvfs), the share chosen from `gio list smb://server/`;
               a sign-in it asks for is entered in a dialog and handed to gio
    It is ANNOUNCED: a held popup "Connecting to <server>..." from the moment it starts
    until it ends, and a failure is told with the reason.
*/
class NetServers : public QObject
{
    Q_OBJECT
public:
    struct Server {
        QString name;           // as Bonjour advertises it: "Boson"
        QString host;           // for a URL: "Boson._smb._tcp.local", or a host name
    };
    struct Share {
        QString path;           // where it is browsed: /Volumes/Pictures, //nas/photos
        QString name;           // "Pictures"
        QString server;         // Server::name it belongs to
        QString host;           // the host as the system spells it, to connect again
    };

    static NetServers &instance();

    /*  Look for computers, and stop looking. GUI thread. Only while the Add Network
        Drive dialog is open (Dialogs/addnetworkdrivedlg.h): it used to run from startup
        to quit. stop() forgets the computers seen. */
    void start();
    void stop();
    /*  The servers seen, plus each connected share's server, by name. */
    QList<Server> servers() const;
    /*  The computers found by the search alone. */
    QList<Server> found() const { return seen; }
    /*  The connected shares, read now. */
    QList<Share> shares() const;
    /*  The computer a path is on, for messages ("from MacBookProRetina"); "the network"
        when no connected share holds it. */
    QString serverOf(const QString &path) const;

    /*  Connect to server: sign in, the system's way, and choose a share unless one is
        given. connectFinished() when it ends. Ignored while one is already connecting to
        the same server. A share already connected must not be asked for. */
    void connectTo(const Server &server, const QString &share, QWidget *parent);
    bool isConnecting(const QString &serverName) const;

    /* Pure helpers, exposed for tests. */
    struct Source { QString host; QString share; QString rawHost = QString(); };
    /*  The server and share a mount came from, from its device string and filesystem
        type: "//me@Boson._smb._tcp.local/Photos" smbfs -> {"Boson", "Photos"};
        "nas.local:/volume1/photos" nfs -> {"nas", "photos"}. Empty for a local mount. */
    static Source parseMountSource(const QString &device, const QString &fsType);
    /*  A gvfs directory name: "smb-share:server=boson.local,share=photos" ->
        {"boson", "photos"}. Empty for anything else. */
    static Source parseGvfsName(const QString &dirName);
    /*  A host as a server name: Bonjour and .local suffixes off, %-escapes decoded. */
    static QString serverNameOf(const QString &host);
    /*  One `avahi-browse -p` line, "+;eth0;IPv4;Boson;_smb._tcp;local" -> "Boson". */
    static QString parseAvahiLine(const QString &line);
    /*  True when name is this computer's own advertisement. */
    static bool isThisComputer(const QString &name);
    /*  Two spellings of one computer compare equal: case, spaces, dashes and the
        .local / Bonjour suffixes ignored
        ("MacBook-Pro-Retina.local" = "MacBookProRetina"). */
    static QString matchKey(const QString &hostOrName);
    /*  DNS-SD / avahi escapes: "MacBook\032Pro" -> "MacBook Pro". */
    static QString decodeDnsEscapes(const QString &s);
    /*  ok = false with this error: the user cancelled. Not a failure to report. */
    static constexpr const char *kCancelled = "cancelled";

signals:
    void serversChanged();
    void connectFinished(const QString &serverName, bool ok, const QString &mountedPath,
                         const QString &error);

private:
    NetServers();
    void browseStarted();
    // called by the platform browse, on the GUI thread
    void found(const QString &name, const QString &host);
    void lost(const QString &name);
    void done(const QString &serverName, bool ok, const QString &path,
              const QString &error);

    QList<Server> seen;
    QStringList connecting;
    bool started = false;

    QHash<QString, int> refs;           // a name seen on several interfaces
    friend struct NetServersPlatform;
};

/*  The per-platform half (netservers.cpp for Windows and Linux, netservers_mac.mm). */
struct NetServersPlatform
{
    static void browse(NetServers *ns);
    /*  Connected shares, server = the raw host they came from (NetServers
        attributes them to a server). */
    static QList<NetServers::Share> connected();
    static void stopBrowse();
    /*  share empty = the user chooses. */
    static void connect(NetServers *ns, const NetServers::Server &server,
                        const QString &share, QWidget *parent);

    // for the platform code, which is not a friend's member function in a lambda
    static void found(NetServers *ns, const QString &name, const QString &host)
    { ns->found(name, host); }
    static void lost(NetServers *ns, const QString &name) { ns->lost(name); }
    static void done(NetServers *ns, const QString &server, bool ok, const QString &path,
                     const QString &error)
    { ns->done(server, ok, path, error); }
};

#endif // NETSERVERS_H
