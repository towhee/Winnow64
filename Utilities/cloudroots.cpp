#include "Utilities/cloudroots.h"

#include <algorithm>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>

#if defined(Q_OS_MAC) || defined(Q_OS_LINUX)
#include <sys/stat.h>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

QMutex rootsMutex;
QList<CloudRoots::Root> cachedRoots;
bool discovered = false;

Qt::CaseSensitivity pathCase()
{
#ifdef Q_OS_LINUX
    return Qt::CaseSensitive;
#else
    return Qt::CaseInsensitive;     // APFS / NTFS defaults
#endif
}

QString clean(const QString &path)
{
    QString p = QDir::cleanPath(QDir::fromNativeSeparators(path));
    while (p.size() > 1 && p.endsWith('/')) p.chop(1);
    return p;
}

#ifdef Q_OS_WIN
void addIfDir(QList<CloudRoots::Root> &out, const QString &path, const QString &name,
              const QString &provider)
{
    if (path.isEmpty()) return;
    const QString p = clean(path);
    if (!QFileInfo(p).isDir()) return;
    for (const CloudRoots::Root &r : out)
        if (r.path.compare(p, Qt::CaseInsensitive) == 0) return;   // same folder twice
    out << CloudRoots::Root{p, name, provider};
}

/* Dropbox records where it keeps its folder(s) in info.json: {"personal": {"path":
   ...}, "business": {"path": ...}}. Either file location, whichever exists. */
void addDropbox(QList<CloudRoots::Root> &out)
{
    const QStringList candidates = {
        qEnvironmentVariable("LOCALAPPDATA") + "/Dropbox/info.json",
        qEnvironmentVariable("APPDATA") + "/Dropbox/info.json",
    };
    for (const QString &f : candidates) {
        QFile file(f);
        if (!file.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        addIfDir(out, o.value("personal").toObject().value("path").toString(),
                 "Dropbox", "Dropbox");
        addIfDir(out, o.value("business").toObject().value("path").toString(),
                 "Dropbox (Business)", "Dropbox");
        return;
    }
    addIfDir(out, qEnvironmentVariable("USERPROFILE") + "/Dropbox", "Dropbox", "Dropbox");
}
#endif

QList<CloudRoots::Root> discover()
{
    QList<CloudRoots::Root> out;
#ifdef Q_OS_MAC
    const QString home = QDir::homePath();
    const QString iCloud = home + "/Library/Mobile Documents/com~apple~CloudDocs";
    if (QFileInfo(iCloud).isDir())
        out << CloudRoots::Root{iCloud, "iCloud Drive", "iCloud Drive"};
    /*  One folder per signed-in File Provider domain. Sorted by the name shown, not
        the folder name, so "Dropbox" comes before "Google Drive" whatever the
        account suffixes say. */
    QDir storage(home + "/Library/CloudStorage");
    QList<CloudRoots::Root> providers;
    const QFileInfoList dirs = storage.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &fi : dirs)
        providers << CloudRoots::rootForStorageFolder(fi.absoluteFilePath());
    CloudRoots::disambiguate(providers);
    std::sort(providers.begin(), providers.end(),
              [](const CloudRoots::Root &a, const CloudRoots::Root &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    out << providers;
#endif
#ifdef Q_OS_WIN
    const QString profile = qEnvironmentVariable("USERPROFILE");
    addIfDir(out, profile + "/iCloudDrive", "iCloud Drive", "iCloud Drive");
    /*  OneDrive sets OneDrive (the default account) and one of OneDriveConsumer /
        OneDriveCommercial per signed-in account. The default repeats one of the
        others, which addIfDir drops. */
    addIfDir(out, qEnvironmentVariable("OneDriveConsumer"), "OneDrive", "OneDrive");
    addIfDir(out, qEnvironmentVariable("OneDriveCommercial"), "OneDrive (Work)", "OneDrive");
    addIfDir(out, qEnvironmentVariable("OneDrive"), "OneDrive", "OneDrive");
    addDropbox(out);
    CloudRoots::disambiguate(out);
#endif
#ifdef Q_OS_LINUX
    /*  No native cloud providers: a Dropbox or Insync folder is an ordinary folder
        in the home directory, already reachable under /home, and never dataless. */
#endif
    return out;
}

} // namespace

CloudRoots::Root CloudRoots::rootForStorageFolder(const QString &folderPath)
{
    const QString path = clean(folderPath);
    const QString folder = path.section('/', -1);
    const int dash = folder.indexOf('-');
    const QString key = dash < 0 ? folder : folder.left(dash);
    const QString account = dash < 0 ? QString() : folder.mid(dash + 1);

    QString provider = key;
    if (key == "GoogleDrive") provider = "Google Drive";
    else if (key == "OneDrive") provider = "OneDrive";
    else if (key == "Box") provider = "Box";

    QString name = provider;
    /*  OneDrive's work accounts are named after the organization ("OneDrive -
        Contoso" in Finder); "Personal" is the consumer account and shows plain. */
    if (key == "OneDrive" && !account.isEmpty() && account != "Personal")
        name = provider + " - " + account;
    return Root{path, name, provider};
}

void CloudRoots::disambiguate(QList<Root> &roots)
{
    QHash<QString, int> uses;
    for (const Root &r : roots) uses[r.name]++;
    for (Root &r : roots) {
        if (uses.value(r.name) < 2) continue;
        const QString folder = r.path.section('/', -1);
        const int dash = folder.indexOf('-');
        const QString account = dash < 0 ? folder : folder.mid(dash + 1);
        r.name += " (" + account + ")";
    }
}

CloudRoots::Root CloudRoots::rootOf(const QString &path, const QList<Root> &roots)
{
    if (path.isEmpty()) return Root();
    const QString p = clean(path);
    const Qt::CaseSensitivity cs = pathCase();
    for (const Root &r : roots) {
        if (!p.startsWith(r.path, cs)) continue;
        if (p.size() == r.path.size() || p.at(r.path.size()) == '/') return r;
    }
    return Root();
}

CloudRoots::Root CloudRoots::rootOf(const QString &path)
{
    return rootOf(path, roots());
}

QString CloudRoots::providerOf(const QString &path, const QList<Root> &roots)
{
    return rootOf(path, roots).provider;
}

QList<CloudRoots::Root> CloudRoots::roots()
{
    QMutexLocker lock(&rootsMutex);
    if (!discovered) {
        cachedRoots = discover();
        discovered = true;
    }
    return cachedRoots;
}

bool CloudRoots::refresh()
{
    const QList<Root> fresh = discover();
    QMutexLocker lock(&rootsMutex);
    bool changed = !discovered || fresh.size() != cachedRoots.size();
    for (int i = 0; !changed && i < fresh.size(); ++i)
        changed = fresh[i].path != cachedRoots[i].path || fresh[i].name != cachedRoots[i].name;
    cachedRoots = fresh;
    discovered = true;
    return changed;
}

QString CloudRoots::providerOf(const QString &path)
{
    return providerOf(path, roots());
}

bool CloudRoots::isInCloudRoot(const QString &path)
{
    return !providerOf(path).isEmpty();
}

bool CloudRoots::isDataless(const QString &path)
{
    if (path.isEmpty()) return false;
#ifdef Q_OS_MAC
    struct stat st;
    if (lstat(QFile::encodeName(path).constData(), &st) != 0) return false;
    return (st.st_flags & SF_DATALESS) != 0;
#endif
#ifdef Q_OS_WIN
    const QString native = QDir::toNativeSeparators(path);
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<const wchar_t*>(native.utf16()));
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;
    return (attrs & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN
                     | FILE_ATTRIBUTE_OFFLINE)) != 0;
#endif
#ifdef Q_OS_LINUX
    return false;
#endif
}
