#include "Utilities/netservers.h"

#include <QHostInfo>
#include <QRegularExpression>
#include <QSysInfo>
#include <QUrl>

/*
    The pure half of NetServers (Utilities/netservers.h): turning what the mount table,
    gvfs, avahi and DNS-SD say into server names. No platform calls, so tst_netservers
    links this file alone.
*/

QString NetServers::decodeDnsEscapes(const QString &s)
{
    /*  "\032" is a decimal byte, "\." a literal character (RFC 6763 4.3). The bytes are
        UTF-8, so collected and decoded together. */
    QByteArray out;
    const QByteArray in = s.toUtf8();
    for (int i = 0; i < in.size(); ++i) {
        auto digit = [&in](int j) { return in[j] >= '0' && in[j] <= '9'; };
        if (in[i] == '\\' && i + 3 < in.size() && digit(i + 1) && digit(i + 2)
            && digit(i + 3)) {
            out.append(char(in.mid(i + 1, 3).toInt()));
            i += 3;
        }
        else if (in[i] == '\\' && i + 1 < in.size()) {
            out.append(in[i + 1]);
            ++i;
        }
        else out.append(in[i]);
    }
    return QString::fromUtf8(out);
}

QString NetServers::serverNameOf(const QString &host)
{
    QString h = QUrl::fromPercentEncoding(host.toUtf8()).trimmed();
    if (h.endsWith('.')) h.chop(1);
    static const QRegularExpression bonjour(R"(\._[A-Za-z0-9-]+\._(tcp|udp)\.local$)",
                                            QRegularExpression::CaseInsensitiveOption);
    h.remove(bonjour);
    if (h.endsWith(".local", Qt::CaseInsensitive)) h.chop(6);
    return decodeDnsEscapes(h);
}

QString NetServers::matchKey(const QString &hostOrName)
{
    QString k = serverNameOf(hostOrName).toLower();
    k.remove(QRegularExpression("[^\\p{L}\\p{N}]"));
    return k;
}

NetServers::Source NetServers::parseMountSource(const QString &device, const QString &fsType)
{
    static const QStringList network = {"smbfs", "cifs", "smb3", "afpfs", "nfs", "nfs4",
                                        "webdav"};
    const QString fs = fsType.toLower();
    if (!network.contains(fs)) return {};
    QString d = device.trimmed();

    if (fs == "webdav") {
        const QUrl u(d);
        const QString share = u.path().section('/', -1, -1, QString::SectionSkipEmpty);
        return {serverNameOf(u.host()), share, u.host()};
    }
    if (fs.startsWith("nfs")) {
        // host:/export/path
        const int colon = d.indexOf(':');
        if (colon <= 0) return {};
        const QString path = d.mid(colon + 1);
        return {serverNameOf(d.left(colon)),
                path.section('/', -1, -1, QString::SectionSkipEmpty), d.left(colon)};
    }
    // smb / afp / cifs: //[user[;domain]@]host[:port]/share[/sub]
    while (d.startsWith('/') || d.startsWith('\\')) d.remove(0, 1);
    d.replace('\\', '/');
    QString hostPart = d.section('/', 0, 0);
    const QString share = QUrl::fromPercentEncoding(d.section('/', 1, 1).toUtf8());
    const int at = hostPart.lastIndexOf('@');
    if (at >= 0) hostPart = hostPart.mid(at + 1);
    const int colon = hostPart.lastIndexOf(':');
    if (colon > 0 && !hostPart.contains("::")) hostPart = hostPart.left(colon);
    if (hostPart.isEmpty()) return {};
    return {serverNameOf(hostPart), share, hostPart};
}

NetServers::Source NetServers::parseGvfsName(const QString &dirName)
{
    /*  smb-share:server=boson.local,share=photos[,user=me]
        afp-volume:host=boson.local,volume=photos */
    const int colon = dirName.indexOf(':');
    if (colon <= 0) return {};
    const QString kind = dirName.left(colon);
    QString host, share;
    for (const QString &kv : dirName.mid(colon + 1).split(',')) {
        const QString key = kv.section('=', 0, 0);
        const QString val = QUrl::fromPercentEncoding(kv.section('=', 1).toUtf8());
        if (key == "server" || key == "host") host = val;
        else if (key == "share" || key == "volume") share = val;
    }
    if (kind != "smb-share" && kind != "afp-volume") return {};
    if (host.isEmpty() || share.isEmpty()) return {};
    return {serverNameOf(host), share, host};
}

QString NetServers::parseAvahiLine(const QString &line)
{
    /*  +;eth0;IPv4;Boson;_smb._tcp;local
        =;eth0;IPv4;Boson;_smb._tcp;local;Boson.local;10.0.0.5;445;
        -;eth0;IPv4;Boson;_smb._tcp;local */
    const QStringList f = line.split(';');
    if (f.size() < 6) return QString();
    if (f[0] != "+" && f[0] != "-" && f[0] != "=") return QString();
    if (f[4] != "_smb._tcp") return QString();
    return decodeDnsEscapes(f[3]);
}

bool NetServers::isThisComputer(const QString &name)
{
    const QString key = matchKey(name);
    if (key.isEmpty()) return false;
    return key == matchKey(QSysInfo::machineHostName())
        || key == matchKey(QHostInfo::localHostName());
}
