// Compiled only on macOS. MRC, like the rest of Winnow's Objective-C++.
//
// The macOS half of NetServers (Utilities/netservers.h): Bonjour browsing with dns_sd,
// and connecting with NetFS, which shows the system's own sign-in and share list.

#include "Utilities/netservers.h"

#include <QHash>
#include <QPointer>
#include <QSocketNotifier>
#include <QUrl>
#include "Main/global.h"

#import <Foundation/Foundation.h>
#import <NetFS/NetFS.h>
#include <dns_sd.h>
#include <cstring>

namespace {

DNSServiceRef browseRef = nullptr;
QPointer<QSocketNotifier> browseNotifier;

void DNSSD_API browseReply(DNSServiceRef, DNSServiceFlags flags, uint32_t,
                           DNSServiceErrorType err, const char *name, const char *type,
                           const char *domain, void *context)
{
    if (err != kDNSServiceErr_NoError || !name) return;
    auto *ns = static_cast<NetServers*>(context);
    const QString n = QString::fromUtf8(name);
    // the service's own name, as the mount table will spell it: Boson._smb._tcp.local
    QString host = n + "." + QString::fromUtf8(type) + QString::fromUtf8(domain);
    while (host.endsWith('.')) host.chop(1);
    if (flags & kDNSServiceFlagsAdd) NetServersPlatform::found(ns, n, host);
    else NetServersPlatform::lost(ns, n);
}

QString errorText(int status)
{
    if (status > 0) return QString::fromLocal8Bit(std::strerror(status));
    return QObject::tr("error %1").arg(status);
}

} // namespace

void NetServersPlatform::browse(NetServers *ns)
{
    /*  dns_sd delivers on a socket; a notifier on the GUI thread drains it, so the
        callbacks above run on the GUI thread. */
    const DNSServiceErrorType err = DNSServiceBrowse(&browseRef, 0,
                                                     kDNSServiceInterfaceIndexAny,
                                                     "_smb._tcp", nullptr, browseReply, ns);
    if (err != kDNSServiceErr_NoError) {
        G::issue("Comment", "Network computers are not listed: DNSServiceBrowse "
                 + QString::number(err), "NetServersPlatform::browse");
        browseRef = nullptr;
        return;
    }
    auto *notifier = new QSocketNotifier(DNSServiceRefSockFD(browseRef),
                                         QSocketNotifier::Read, ns);
    browseNotifier = notifier;
    QObject::connect(notifier, &QSocketNotifier::activated, ns, [notifier] {
        if (!browseRef) return;
        if (DNSServiceProcessResult(browseRef) != kDNSServiceErr_NoError) {
            /*  The daemon went away (mDNSResponder restarted): stop listening rather
                than spin on a dead socket. */
            notifier->setEnabled(false);
            DNSServiceRefDeallocate(browseRef);
            browseRef = nullptr;
        }
    });
}

void NetServersPlatform::stopBrowse()
{
    // the notifier first: it watches the socket the deallocation closes
    if (browseNotifier) {
        browseNotifier->setEnabled(false);
        browseNotifier->deleteLater();
        browseNotifier = nullptr;
    }
    if (browseRef) DNSServiceRefDeallocate(browseRef);
    browseRef = nullptr;
}

QList<NetServers::Share> NetServersPlatform::connected()
{
    extern QList<NetServers::Share> netServersMountedShares();
    return netServersMountedShares();
}

void NetServersPlatform::connect(NetServers *ns, const NetServers::Server &server,
                                 const QString &share, QWidget *)
{
    /*  smb://Boson._smb._tcp.local -- the Bonjour service, as Finder addresses it -- or
        the host a mounted share came from. No user in the URL, and the UI allowed: NetFS
        asks for the sign-in (or uses the keychain) and, when no share is given, shows
        the share list, as Finder's "Connect As" does. */
    const QString host = server.host.contains("._smb.")
        ? QString::fromLatin1(QUrl::toPercentEncoding(server.name)) + "._smb._tcp.local"
        : server.host;
    const QString urlText = "smb://" + host
        + (share.isEmpty() ? QString()
                           : "/" + QString::fromLatin1(QUrl::toPercentEncoding(share)));
    CFURLRef url = CFURLCreateWithString(nullptr, urlText.toCFString(), nullptr);
    if (!url) {
        NetServersPlatform::done(ns, server.name, false, {},
                                 QObject::tr("not a valid address: %1").arg(urlText));
        return;
    }
    CFMutableDictionaryRef open =
        CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(open, kNAUIOptionKey, kNAUIOptionAllowUI);

    QPointer<NetServers> self(ns);
    const QString name = server.name;
    AsyncRequestID request = nullptr;
    const int rc = NetFSMountURLAsync(url, nullptr, nullptr, nullptr, open, nullptr,
                                      &request, dispatch_get_main_queue(),
                                      ^(int status, AsyncRequestID, CFArrayRef mountpoints) {
        QString path;
        if ((status == 0 || status == EEXIST) && mountpoints
            && CFArrayGetCount(mountpoints) > 0)
            path = QString::fromCFString(
                static_cast<CFStringRef>(CFArrayGetValueAtIndex(mountpoints, 0)));
        /*  Already mounted (by Finder, meanwhile): what was asked for is there. */
        const bool ok = status == 0 || status == EEXIST;
        QString error;
        if (status == -128 /* userCanceledErr */ || status == ECANCELED)
            error = NetServers::kCancelled;
        else if (!ok) error = errorText(status);
        if (self) NetServersPlatform::done(self, name, ok, path, error);
    });
    CFRelease(open);
    CFRelease(url);
    if (rc != 0) NetServersPlatform::done(ns, server.name, false, {}, errorText(rc));
}
