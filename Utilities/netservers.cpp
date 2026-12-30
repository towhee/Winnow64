#include "Utilities/netservers.h"

#include <QCollator>
#include <QDir>
#include <QPointer>
#include <QFile>
#include <QThreadPool>
#include <QWidget>
#include "Main/global.h"
#include "Utilities/popup.h"

#if defined(Q_OS_WIN)
#include <QInputDialog>
#include <windows.h>
#include <windns.h>
#include <lm.h>
#include <winnetwk.h>
#pragma comment(lib, "dnsapi.lib")
#pragma comment(lib, "netapi32.lib")
#pragma comment(lib, "mpr.lib")
#elif defined(Q_OS_MAC)
#include <sys/mount.h>
#include <sys/param.h>
#else
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QProcess>
#include <dirent.h>
#include <unistd.h>
#endif

/*  See netservers.h. Platform halves: Windows and Linux at the end of this file, macOS
    in netservers_mac.mm, the parsers in netserversparse.cpp. */

NetServers &NetServers::instance()
{
    static NetServers *self = new NetServers;
    return *self;
}

NetServers::NetServers() : QObject(nullptr) {}

void NetServers::start()
{
    if (started) return;
    started = true;
    if (G::isLogger) G::log("NetServers::start");
    NetServersPlatform::browse(this);
}

void NetServers::stop()
{
    if (!started) return;
    started = false;
    if (G::isLogger) G::log("NetServers::stop");
    NetServersPlatform::stopBrowse();
    seen.clear();
    refs.clear();
}

void NetServers::found(const QString &name, const QString &host)
{
    if (!started) return;                           // an answer that came after stop()
    if (name.isEmpty() || isThisComputer(name)) return;
    if (refs[name]++ > 0) return;                   // seen on another interface too
    seen.append({name, host});
    QCollator c;
    c.setNumericMode(true);
    c.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(seen.begin(), seen.end(), [&c](const Server &a, const Server &b) {
        return c.compare(a.name, b.name) < 0;
    });
    emit serversChanged();
}

void NetServers::lost(const QString &name)
{
    auto it = refs.find(name);
    if (it == refs.end()) return;
    if (--it.value() > 0) return;
    refs.erase(it);
    seen.removeIf([&name](const Server &s) { return s.name == name; });
    emit serversChanged();
}

QString NetServers::serverOf(const QString &path) const
{
    for (const Share &s : shares()) {
        if (path == s.path || path.startsWith(s.path + "/"))
            return s.server.isEmpty() ? tr("the network") : s.server;
    }
    return tr("the network");
}

QList<NetServers::Share> NetServers::shares() const
{
    QList<Share> out = NetServersPlatform::connected();
    for (Share &sh : out) {
        /*  Attributed to a server Bonjour named, when one matches -- the mount says
            "MacBookProRetina._smb._tcp.local" or "macbook-pro-retina.local", the tree
            says "MacBookProRetina" -- else to its own host name. */
        const QString key = matchKey(sh.server);
        QString name = serverNameOf(sh.server);
        for (const Server &s : seen)
            if (matchKey(s.name) == key || matchKey(s.host) == key) { name = s.name; break; }
        sh.server = name;
    }
    return out;
}

QList<NetServers::Server> NetServers::servers() const
{
    QList<Server> out = seen;
    for (const Share &sh : shares()) {
        bool known = false;
        for (const Server &s : std::as_const(out)) known |= s.name == sh.server;
        if (!known) out.append({sh.server, sh.server});
    }
    return out;
}

bool NetServers::isConnecting(const QString &serverName) const
{
    return connecting.contains(serverName);
}

void NetServers::connectTo(const Server &server, const QString &share, QWidget *parent)
{
    const QString serverName = server.name;
    if (serverName.isEmpty() || connecting.contains(serverName)) return;
    if (G::isLogger) G::log("NetServers::connectTo", serverName + " " + server.host);
    connecting << serverName;
    /*  Held until done(): the sign-in and the share list are the system's, and may take
        as long as the user does, or as long as a sleeping server takes to wake. */
    if (G::popup)
        G::popup->showPopupNow(share.isEmpty()
                                   ? tr("Connecting to %1 ...\n"
                                        "Sign in and choose a shared folder if asked.")
                                         .arg(serverName)
                                   : tr("Connecting to %1 on %2 ...\n"
                                        "Sign in if asked.").arg(share, serverName),
                               0, true, 0.75);
    NetServersPlatform::connect(this, server, share, parent);
}

void NetServers::done(const QString &serverName, bool ok, const QString &path,
                      const QString &error)
{
    connecting.removeAll(serverName);
    if (G::isLogger)
        G::log("NetServers::done", serverName + (ok ? " -> " + path : " failed: " + error));
    emit connectFinished(serverName, ok, path, error);
    // the popup LAST: the handler above has already started showing the share
    if (G::popup) G::popup->reset();
    if (!ok && error != QLatin1String(kCancelled)) {
        G::issue("Warning", "Could not connect to " + serverName + ": " + error,
                 "NetServers::done");
        if (G::popup)
            G::popup->showPopup(tr("Could not connect to %1:\n%2").arg(serverName, error),
                                6000, true, 0.75);
    }
}

#if !defined(Q_OS_WIN)
/*  macOS and Linux: network filesystems in the mount table. Not static: the macOS
    half (netservers_mac.mm) uses it too.

    THE TABLE AS IT STANDS, never a question to a server: this runs on the GUI thread, at
    startup and on every activation, and QStorageInfo::mountedVolumes asks every volume
    for its size, which on a share whose computer is asleep waits for it. MNT_NOWAIT and
    /proc/self/mounts answer from the kernel's own memory. */
QList<NetServers::Share> netServersMountedShares()
{
    QList<NetServers::Share> out;
    auto note = [&out](const QString &device, const QString &fsType, const QString &root) {
        const NetServers::Source src = NetServers::parseMountSource(device, fsType);
        if (src.host.isEmpty()) return;
        const QString name = src.share.isEmpty() ? QDir(root).dirName() : src.share;
        out.append({root, name, src.host, src.rawHost});
    };
#if defined(Q_OS_MAC)
    int n = getfsstat(nullptr, 0, MNT_NOWAIT);
    if (n <= 0) return out;
    QList<struct statfs> table(n + 8);              // room for one mounted meanwhile
    n = getfsstat(table.data(), int(table.size() * sizeof(struct statfs)), MNT_NOWAIT);
    for (int i = 0; i < n; ++i)
        note(QString::fromUtf8(table[i].f_mntfromname),
             QString::fromUtf8(table[i].f_fstypename),
             QFile::decodeName(table[i].f_mntonname));
#else
    QFile f("/proc/self/mounts");
    if (!f.open(QIODevice::ReadOnly)) return out;
    /*  "device root type options 0 0", with a space in a name written \040. */
    auto plain = [](QByteArray s) {
        s.replace("\\040", " ").replace("\\011", "\t").replace("\\134", "\\");
        return QFile::decodeName(s);
    };
    for (const QByteArray &line : f.readAll().split('\n')) {
        const QList<QByteArray> w = line.split(' ');
        if (w.size() >= 3) note(plain(w[0]), QString::fromUtf8(w[2]), plain(w[1]));
    }
#endif
    return out;
}
#endif

#if defined(Q_OS_WIN)
/*------------------------------------------------------------------------------
Windows
------------------------------------------------------------------------------*/

namespace {

NetServers *browseTarget = nullptr;
DNS_SERVICE_CANCEL browseCancel{};
bool browsing = false;

void WINAPI browseCallback(DWORD status, PVOID, PDNS_RECORD records)
{
    if (status == ERROR_SUCCESS) {
        for (PDNS_RECORD r = records; r; r = r->pNext) {
            if (r->wType != DNS_TYPE_PTR || !r->Data.PTR.pNameHost) continue;
            const QString full = QString::fromWCharArray(r->Data.PTR.pNameHost);
            const QString name = NetServers::decodeDnsEscapes(full.section("._smb.", 0, 0));
            const bool gone = r->dwTtl == 0;            // an mDNS goodbye
            QMetaObject::invokeMethod(browseTarget, [name, full, gone] {
                if (gone) NetServersPlatform::lost(browseTarget, name);
                else NetServersPlatform::found(browseTarget, name, full);
            }, Qt::QueuedConnection);
        }
    }
    if (records) DnsRecordListFree(records, DnsFreeRecordList);
}

QString errorText(DWORD rc)
{
    return qt_error_string(int(rc));
}

/*  A host Windows can reach by name: Bonjour's instance name is not one, but macOS
    derives the .local host name from it (spaces become dashes), and Windows 10
    resolves .local names by mDNS. */
QString reachableHost(const NetServers::Server &server)
{
    if (server.host.contains("._smb.")) {
        QString h = server.name;
        h.replace(' ', '-');
        return h + ".local";
    }
    return server.host;
}

} // namespace

void NetServersPlatform::browse(NetServers *ns)
{
    browseTarget = ns;
    DNS_SERVICE_BROWSE_REQUEST req{};
    req.Version = DNS_QUERY_REQUEST_VERSION1;
    req.InterfaceIndex = 0;
    req.QueryName = L"_smb._tcp.local";
    req.pBrowseCallback = browseCallback;
    req.pQueryContext = nullptr;
    const DNS_STATUS st = DnsServiceBrowse(&req, &browseCancel);
    browsing = st == DNS_REQUEST_PENDING;
    if (!browsing)
        G::issue("Comment", "Network computers are not listed: DnsServiceBrowse "
                 + QString::number(st), "NetServersPlatform::browse");
}

void NetServersPlatform::stopBrowse()
{
    if (browsing) DnsServiceBrowseCancel(&browseCancel);
    browsing = false;
}

QList<NetServers::Share> NetServersPlatform::connected()
{
    QList<NetServers::Share> out;
    HANDLE h = nullptr;
    if (WNetOpenEnumW(RESOURCE_CONNECTED, RESOURCETYPE_DISK, 0, nullptr, &h) != NO_ERROR)
        return out;
    QByteArray buf(16384, Qt::Uninitialized);
    for (;;) {
        DWORD count = DWORD(-1);
        DWORD size = DWORD(buf.size());
        const DWORD rc = WNetEnumResourceW(h, &count, buf.data(), &size);
        if (rc == ERROR_MORE_DATA) { buf.resize(int(size)); continue; }
        if (rc != NO_ERROR) break;
        auto *nr = reinterpret_cast<NETRESOURCEW*>(buf.data());
        for (DWORD i = 0; i < count; ++i) {
            if (!nr[i].lpRemoteName) continue;
            const QString remote =
                QDir::fromNativeSeparators(QString::fromWCharArray(nr[i].lpRemoteName));
            const QString host = remote.section('/', 2, 2);
            const QString share = remote.section('/', 3, 3);
            if (host.isEmpty() || share.isEmpty()) continue;
            const QString local = nr[i].lpLocalName
                ? QString::fromWCharArray(nr[i].lpLocalName) + "/" : QString();
            const QString path = local.isEmpty() ? "//" + host + "/" + share : local;
            out.append({path, share, host, host});
        }
    }
    WNetCloseEnum(h);
    return out;
}

void NetServersPlatform::connect(NetServers *ns, const NetServers::Server &server,
                                 const QString &wanted, QWidget *parent)
{
    /*  On a pool thread, because every step can wait on the network. The sign-in
        (CONNECT_PROMPT) is the Windows credential dialog, owned by Winnow's window. */
    QPointer<NetServers> self(ns);
    QPointer<QWidget> owner(parent);
    const QString name = server.name;
    const QString host = reachableHost(server);
    const HWND hwnd = parent ? reinterpret_cast<HWND>(parent->window()->winId()) : nullptr;
    QThreadPool::globalInstance()->start([self, owner, name, host, hwnd, wanted] {
        const std::wstring unc = (QStringLiteral("\\\\") + host).toStdWString();
        auto listShares = [&unc](QStringList &names) -> DWORD {
            SHARE_INFO_1 *info = nullptr;
            DWORD read = 0, total = 0;
            const NET_API_STATUS st =
                NetShareEnum(const_cast<LPWSTR>(unc.c_str()), 1,
                             reinterpret_cast<LPBYTE*>(&info), MAX_PREFERRED_LENGTH,
                             &read, &total, nullptr);
            if (st == NERR_Success && info) {
                for (DWORD i = 0; i < read; ++i) {
                    const DWORD type = info[i].shi1_type;
                    if ((type & STYPE_MASK) != STYPE_DISKTREE || (type & STYPE_SPECIAL))
                        continue;
                    names << QString::fromWCharArray(info[i].shi1_netname);
                }
            }
            if (info) NetApiBufferFree(info);
            return st;
        };
        auto finish = [self, name](bool ok, const QString &path, const QString &error) {
            QMetaObject::invokeMethod(qApp, [self, name, ok, path, error] {
                if (self) NetServersPlatform::done(self, name, ok, path, error);
            }, Qt::QueuedConnection);
        };

        QStringList names;
        DWORD st = listShares(names);
        if (st == ERROR_ACCESS_DENIED || st == ERROR_LOGON_FAILURE
            || st == ERROR_SESSION_CREDENTIAL_CONFLICT) {
            std::wstring ipc = unc + L"\\IPC$";
            NETRESOURCEW nr{};
            nr.dwType = RESOURCETYPE_ANY;
            nr.lpRemoteName = ipc.data();
            const DWORD rc = WNetAddConnection3W(hwnd, &nr, nullptr, nullptr,
                                                 CONNECT_INTERACTIVE | CONNECT_PROMPT);
            if (rc == ERROR_CANCELLED) { finish(false, {}, NetServers::kCancelled); return; }
            if (rc != NO_ERROR) { finish(false, {}, errorText(rc)); return; }
            names.clear();
            st = listShares(names);
        }
        if (st != NERR_Success) { finish(false, {}, errorText(st)); return; }
        if (!wanted.isEmpty()) {
            if (!names.contains(wanted, Qt::CaseInsensitive)) {
                finish(false, {}, QObject::tr("it does not share a folder named %1")
                                      .arg(wanted));
                return;
            }
            names = QStringList{wanted};
        }
        if (names.isEmpty()) {
            finish(false, {}, QObject::tr("it has no shared folders, or none you may open"));
            return;
        }

        // the share: chosen on the GUI thread, connected back here
        QMetaObject::invokeMethod(qApp, [self, owner, name, host, hwnd, names, finish] {
            QString share = names.first();
            if (names.size() > 1) {
                bool ok = false;
                share = QInputDialog::getItem(owner, QObject::tr("Connect to %1").arg(name),
                                              QObject::tr("Shared folder:"), names, 0,
                                              false, &ok);
                if (!ok) { finish(false, {}, NetServers::kCancelled); return; }
            }
            QThreadPool::globalInstance()->start([host, share, hwnd, finish] {
                std::wstring remote =
                    (QStringLiteral("\\\\") + host + "\\" + share).toStdWString();
                NETRESOURCEW nr{};
                nr.dwType = RESOURCETYPE_DISK;
                nr.lpRemoteName = remote.data();
                const DWORD rc = WNetAddConnection3W(hwnd, &nr, nullptr, nullptr,
                                                     CONNECT_INTERACTIVE);
                if (rc == NO_ERROR || rc == ERROR_SESSION_CREDENTIAL_CONFLICT
                    || rc == ERROR_ALREADY_ASSIGNED)
                    finish(true, "//" + host + "/" + share, {});
                else if (rc == ERROR_CANCELLED) finish(false, {}, NetServers::kCancelled);
                else finish(false, {}, errorText(rc));
            });
        }, Qt::QueuedConnection);
    });
}

#elif !defined(Q_OS_MAC)
/*------------------------------------------------------------------------------
Linux
------------------------------------------------------------------------------*/

namespace {

QString gvfsDir()
{
    return QString("/run/user/%1/gvfs").arg(getuid());
}

/*  Run a short command; stdin is `input` (closed after). */
bool run(const QString &program, const QStringList &args, QString &out, QString &err,
         const QByteArray &input = QByteArray(), int timeoutMs = 30000)
{
    QProcess p;
    p.start(program, args);
    if (!p.waitForStarted(5000)) { err = p.errorString(); return false; }
    if (!input.isEmpty()) p.write(input);
    p.closeWriteChannel();
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        err = QObject::tr("no answer from the server");
        return false;
    }
    out = QString::fromUtf8(p.readAllStandardOutput());
    err = QString::fromUtf8(p.readAllStandardError()).trimmed();
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

/*  gio's own sign-in questions, answered: user, domain, password, in that order. */
bool askCredentials(QWidget *parent, const QString &server, QByteArray &answers)
{
    QDialog d(parent);
    d.setWindowTitle(QObject::tr("Connect to %1").arg(server));
    auto *form = new QFormLayout(&d);
    auto *user = new QLineEdit(qEnvironmentVariable("USER"));
    auto *domain = new QLineEdit("WORKGROUP");
    auto *pass = new QLineEdit;
    pass->setEchoMode(QLineEdit::Password);
    form->addRow(QObject::tr("Name:"), user);
    form->addRow(QObject::tr("Domain:"), domain);
    form->addRow(QObject::tr("Password:"), pass);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    pass->setFocus();
    if (d.exec() != QDialog::Accepted) return false;
    answers = (user->text() + "\n" + domain->text() + "\n" + pass->text() + "\n").toUtf8();
    return true;
}

} // namespace

namespace { QPointer<QProcess> avahi; }

void NetServersPlatform::stopBrowse()
{
    if (!avahi) return;
    avahi->disconnect();
    avahi->kill();
    avahi->waitForFinished(500);
    avahi->deleteLater();
    avahi = nullptr;
}

void NetServersPlatform::browse(NetServers *ns)
{
    /*  avahi-browse, kept running: '=' lines name a resolved server (with its host
        name), '-' lines one that left. Missing (avahi-utils not installed): no servers
        are listed, and connected shares still are. */
    auto *p = new QProcess(ns);
    avahi = p;
    QObject::connect(p, &QProcess::readyReadStandardOutput, ns, [ns, p] {
        while (p->canReadLine()) {
            const QString line = QString::fromUtf8(p->readLine()).trimmed();
            const QString name = NetServers::parseAvahiLine(line);
            if (name.isEmpty()) continue;
            if (line.startsWith('-')) NetServersPlatform::lost(ns, name);
            else if (line.startsWith('=')) {
                const QString host = line.section(';', 6, 6);
                NetServersPlatform::found(ns, name, host.isEmpty() ? name + ".local" : host);
            }
        }
    });
    QObject::connect(p, &QProcess::errorOccurred, ns, [](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            G::issue("Comment", "Network computers are not listed: avahi-browse is not "
                     "installed (avahi-utils)", "NetServersPlatform::browse");
    });
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, p, [p] { p->kill(); });
    p->start("avahi-browse", {"-p", "-r", "-k", "_smb._tcp"});
}

QList<NetServers::Share> NetServersPlatform::connected()
{
    QList<NetServers::Share> out = netServersMountedShares();
    // what the file manager's "Connect to Server" made: gvfs FUSE directories
    const QDir gvfs(gvfsDir());
    // names only: a stat of one waits for its server
    QStringList names;
    if (DIR *dir = opendir(QFile::encodeName(gvfs.path()).constData())) {
        while (const dirent *e = readdir(dir)) names << QFile::decodeName(e->d_name);
        closedir(dir);
    }
    for (const QString &d : std::as_const(names)) {
        const NetServers::Source src = NetServers::parseGvfsName(d);
        if (src.host.isEmpty()) continue;
        out.append({gvfs.filePath(d), src.share, src.host, src.rawHost});
    }
    return out;
}

void NetServersPlatform::connect(NetServers *ns, const NetServers::Server &server,
                                 const QString &wanted, QWidget *parent)
{
    QPointer<NetServers> self(ns);
    QPointer<QWidget> owner(parent);
    const QString name = server.name;
    const QString host = server.host.contains('.') ? server.host : server.host + ".local";
    auto finish = [self, name](bool ok, const QString &path, const QString &error) {
        QMetaObject::invokeMethod(qApp, [self, name, ok, path, error] {
            if (self) NetServersPlatform::done(self, name, ok, path, error);
        }, Qt::QueuedConnection);
    };
    QThreadPool::globalInstance()->start([owner, name, host, wanted, finish] {
        const QString base = "smb://" + host + "/";
        QString out, err;
        run("gio", {"mount", base}, out, err);              // may already be mounted
        /*  A share asked for by name needs no list, which a guest may be refused. */
        if (wanted.isEmpty() && !run("gio", {"list", base}, out, err)) {
            finish(false, {}, err.isEmpty() ? QObject::tr("the shares could not be listed")
                                             : err);
            return;
        }
        QStringList names;
        if (!wanted.isEmpty()) {
            names << wanted;
            out.clear();
        }
        for (QString n : out.split('\n', Qt::SkipEmptyParts)) {
            n = n.trimmed();
            if (n.endsWith('/')) n.chop(1);
            if (!n.isEmpty() && !n.endsWith('$')) names << n;
        }
        if (names.isEmpty()) {
            finish(false, {}, QObject::tr("it has no shared folders, or none you may open"));
            return;
        }
        QMetaObject::invokeMethod(qApp, [owner, name, host, names, finish] {
            QString share = names.first();
            if (names.size() > 1) {
                bool ok = false;
                share = QInputDialog::getItem(owner, QObject::tr("Connect to %1").arg(name),
                                              QObject::tr("Shared folder:"), names, 0,
                                              false, &ok);
                if (!ok) { finish(false, {}, NetServers::kCancelled); return; }
            }
            auto mountWith = [owner, name, host, share, finish](const QByteArray &answers) {
                QThreadPool::globalInstance()->start([owner, name, host, share, answers,
                                                      finish] {
                    QString out, err;
                    const bool ok = run("gio", {"mount", "smb://" + host + "/" + share},
                                        out, err, answers);
                    if (!ok && answers.isEmpty()) {
                        // signed in as a guest and refused: ask, then try again
                        QMetaObject::invokeMethod(qApp, [owner, name, host, share,
                                                         finish] {
                            QByteArray a;
                            if (!askCredentials(owner, name, a)) {
                                finish(false, {}, NetServers::kCancelled);
                                return;
                            }
                            QThreadPool::globalInstance()->start([host, share, a,
                                                                  finish] {
                                QString o, e;
                                if (!run("gio", {"mount", "smb://" + host + "/" + share},
                                         o, e, a)) {
                                    finish(false, {}, e);
                                    return;
                                }
                                finish(true, {}, {});
                            });
                        }, Qt::QueuedConnection);
                        return;
                    }
                    if (!ok && !err.contains("already mounted", Qt::CaseInsensitive)) {
                        finish(false, {}, err);
                        return;
                    }
                    finish(true, {}, {});
                });
            };
            mountWith(QByteArray());
        }, Qt::QueuedConnection);
    });
}
#endif
