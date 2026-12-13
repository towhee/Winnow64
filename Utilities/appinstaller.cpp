#include "appinstaller.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#endif

namespace AppInstaller {

/* The relaunched Winnow inherits this process's environment (macOS `open` passes it
   on, and so does the Windows installer).  Drop the update-test variables
   (MW::checkForUpdate) first, or the new copy would offer the same test release again
   at startup. */
static void clearTestEnvironment()
{
    qunsetenv("WINNOW_UPDATE_TAG");
    qunsetenv("WINNOW_UPDATE_AS_VERSION");
}

QString updateDir()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (dir.isEmpty()) dir = QDir::tempPath();
    dir = QDir(dir).filePath("Update");
    QDir().mkpath(dir);
    return dir;
}

QString takeLastInstallFailure()
{
    const QString log = QDir(updateDir()).filePath("install.log");
    QFile f(log);
    if (!f.open(QIODevice::ReadWrite | QIODevice::Text)) return QString();
    const QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
    // the last install is everything after the last "=== " line
    int start = -1;
    for (int i = lines.size() - 1; i >= 0; --i)
        if (lines.at(i).startsWith("=== ")) { start = i; break; }
    if (start < 0 || lines.at(start).startsWith("=== reported")) return QString();
    QString failed;
    for (int i = start + 1; i < lines.size(); ++i)
        if (lines.at(i).startsWith("FAILED:")) failed = lines.at(i).mid(7).trimmed();
    if (failed.isEmpty()) return QString();
    f.seek(f.size());
    f.write("=== reported\n");
    return failed;
}

#ifdef Q_OS_MAC

/* Designated requirement every update must satisfy: Winnow's bundle id, signed with a
   Developer ID certificate issued to our team.  Checked with codesign before the new
   bundle is staged, so a tampered or foreign DMG is never installed. */
static const char *kRequirement =
    "identifier \"com.winnow.Winnow\" and anchor apple generic"
    " and certificate leaf[subject.OU] = \"2663CS489R\"";

/* Set by prepare() for launchFinisher(), which runs after it on the GUI thread. */
static QString stagedBundle;        // <Applications>/.WinnowUpdate.app
static QString newBundle;           // <Applications>/<name of the bundle in the DMG>

static QString runningBundle()
{
    QDir d(QCoreApplication::applicationDirPath());     // .../Winnow.app/Contents/MacOS
    d.cdUp();
    d.cdUp();
    return d.absolutePath();
}

/* Runs a tool to completion; on failure *error gets its output. */
static bool run(const QString &program, const QStringList &args, int timeoutMs,
                QString &error, QString *output = nullptr)
{
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(program, args);
    if (!p.waitForStarted(10000)) {
        error = "Could not run " + program;
        return false;
    }
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(2000);
        error = QFileInfo(program).fileName() + " timed out.";
        return false;
    }
    const QString out = QString::fromUtf8(p.readAll()).trimmed();
    if (output) *output = out;
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        error = QFileInfo(program).fileName() + " failed: " + out;
        return false;
    }
    return true;
}

bool canInstallInPlace(QString *reason)
{
    auto no = [reason](const QString &why) { if (reason) *reason = why; return false; };

    const QString bundle = runningBundle();
    const QFileInfo bundleInfo(bundle);
    const QFileInfo parentInfo(bundleInfo.absolutePath());
    if (!bundle.endsWith(".app"))
        return no("Winnow is not running from an application bundle.");
    if (bundle.startsWith("/Volumes/") && parentInfo.fileName() != "Applications")
        return no("Winnow is running from a disk image.");
    if (bundle.contains("/AppTranslocation/"))
        return no("macOS is running Winnow from a temporary location "
                  "(move it to the Applications folder).");
    if (parentInfo.fileName() != "Applications")
        return no("Winnow is not in an Applications folder.");
    if (!parentInfo.isWritable() || !bundleInfo.isWritable())
        return no("You do not have permission to change " + parentInfo.absoluteFilePath() + ".");
    return true;
}

bool prepare(const QString &installerPath, QString &error)
{
    stagedBundle.clear();
    newBundle.clear();

    const QString parent = QFileInfo(runningBundle()).absolutePath();
    const QString mount = QDir(QDir::tempPath())
        .filePath(QString("WinnowUpdateMount-%1").arg(QCoreApplication::applicationPid()));
    QDir().mkpath(mount);

    if (!run("/usr/bin/hdiutil", {"attach", "-nobrowse", "-readonly", "-noautoopen",
                                  "-mountpoint", mount, installerPath}, 180000, error))
        return false;

    bool ok = false;
    do {
        const QStringList apps = QDir(mount).entryList({"*.app"}, QDir::Dirs);
        if (apps.isEmpty()) {
            error = "The update disk image does not contain Winnow.";
            break;
        }
        const QString app = QDir(mount).filePath(apps.first());

        if (!run("/usr/bin/codesign", {"--verify", "--deep", "--strict",
                                       QString("-R=") + kRequirement, app}, 300000, error)) {
            error = "The update is not signed by the Winnow developer, so it was not "
                    "installed.\n\n" + error;
            break;
        }

        const QString staged = QDir(parent).filePath(".WinnowUpdate.app");
        if (QFileInfo::exists(staged)) QDir(staged).removeRecursively();
        // ditto keeps the signature, extended attributes and symlinks intact
        if (!run("/usr/bin/ditto", {app, staged}, 600000, error)) {
            QDir(staged).removeRecursively();
            break;
        }
        stagedBundle = staged;
        newBundle = QDir(parent).filePath(apps.first());
        ok = true;
    } while (false);

    QString ignore;
    if (!run("/usr/bin/hdiutil", {"detach", mount}, 60000, ignore))
        run("/usr/bin/hdiutil", {"detach", "-force", mount}, 60000, ignore);
    QDir().rmdir(mount);
    return ok;
}

/*
    Args: $1 pid to wait for, $2 staged bundle, $3 new bundle path, $4 running (old)
    bundle, $5 DMG.  set_aside moves a bundle to the Trash (its new path in $aside);
    failing that (the Trash is privacy-protected on some systems) it returns non-zero
    and the bundle stays put.
*/
static const char *kFinisherScript = R"SH(#!/bin/sh
pid="$1"; staged="$2"; new="$3"; old="$4"; dmg="$5"
echo "=== $(date) install $new (replacing $old)"
while kill -0 "$pid" 2>/dev/null; do sleep 0.5; done

set_aside() {
    aside="$HOME/.Trash/$(basename "$1" .app) $(date +%Y-%m-%d_%H%M%S).app"
    mv "$1" "$aside"
}

fail() {
    echo "FAILED: $1"
    rm -rf "$staged"
    [ -d "$old" ] && open "$old"
    open "$dmg"
    exit 1
}

if [ "$new" = "$old" ]; then
    set_aside "$old" || fail "could not move $old aside"
    if ! mv "$staged" "$new"; then
        mv "$aside" "$old"
        fail "could not move the new version into place"
    fi
else
    if [ -e "$new" ]; then set_aside "$new" || fail "could not replace $new"; fi
    mv "$staged" "$new" || fail "could not move the new version into place"
    set_aside "$old" || echo "kept the previous version at $old"
fi

echo "installed; launching"
open "$new"
rm -f "$dmg"
exit 0
)SH";

bool launchFinisher(const QString &installerPath, QString &error)
{
    if (stagedBundle.isEmpty() || newBundle.isEmpty()) {
        error = "The update was not prepared.";
        return false;
    }
    const QString scriptPath = QDir(updateDir()).filePath("install.sh");
    QFile f(scriptPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        error = "Could not write " + scriptPath;
        return false;
    }
    f.write(kFinisherScript);
    f.close();

    clearTestEnvironment();
    const QString log = QDir(updateDir()).filePath("install.log");
    const QString cmd = QString("/bin/sh \"$0\" \"$@\" >>\"%1\" 2>&1").arg(log);
    const QStringList args = {"-c", cmd, scriptPath,
                              QString::number(QCoreApplication::applicationPid()),
                              stagedBundle, newBundle, runningBundle(), installerPath};
    if (!QProcess::startDetached("/bin/sh", args)) {
        error = "Could not start the update installer.";
        return false;
    }
    return true;
}

bool relaunchAfterExit(QString &error)
{
    /* $1 pid to wait for, $2 the running bundle.  `open` rather than the executable so
       the new copy is a normal LaunchServices launch (Dock icon, activation). */
    clearTestEnvironment();
    const QString script =
        "while kill -0 \"$1\" 2>/dev/null; do sleep 0.2; done; open \"$2\"";
    const QStringList args = {"-c", script, "sh",
                              QString::number(QCoreApplication::applicationPid()),
                              runningBundle()};
    if (!QProcess::startDetached("/bin/sh", args)) {
        error = "Could not start the helper that reopens Winnow.";
        return false;
    }
    return true;
}

#elif defined(Q_OS_WIN)

bool canInstallInPlace(QString *reason)
{
    // the Inno Setup uninstaller sits beside Winnow.exe in an installed copy
    if (QFileInfo::exists(QDir(QCoreApplication::applicationDirPath()).filePath("unins000.exe")))
        return true;
    if (reason) *reason = "This copy of Winnow was not installed by the Winnow installer.";
    return false;
}

bool prepare(const QString &, QString &)
{
    return true;
}

bool launchFinisher(const QString &installerPath, QString &error)
{
    clearTestEnvironment();

    /* ShellExecute rather than QProcess::startDetached (CreateProcess): the installer
       must elevate to write Program Files, and only ShellExecute raises the UAC prompt
       for an executable that asks for it. */
    /* /STATUSFILE: the installer writes "=== install", then "installed" or "FAILED:" to
       the same install.log the macOS and Linux finishers use, so takeLastInstallFailure
       reports a failed install at the next start; if it stops early it also reopens the
       previous Winnow (winnow.iss DeinitializeSetup). /LOG: its own detailed log beside
       it. /ALLUSERS or /CURRENTUSER: the scope this copy was installed with -- a copy
       under %LOCALAPPDATA% was installed "only for me" and must not ask for admin. */
    const QString dir = QDir::toNativeSeparators(updateDir());
    const QString appDir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
    const QString localAppData = QDir::toNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"));
    const bool perUser = !localAppData.isEmpty()
                         && appDir.startsWith(localAppData, Qt::CaseInsensitive);
    const QString params =
        QString("/SILENT /SUPPRESSMSGBOXES /NORESTART /RELAUNCH=1 /WAITPID=%1 %2 "
                "/LOG=\"%3\\install-win.log\" /STATUSFILE=\"%3\\install.log\"")
            .arg(QCoreApplication::applicationPid())
            .arg(perUser ? "/CURRENTUSER" : "/ALLUSERS")
            .arg(dir);
    const QString file = QDir::toNativeSeparators(installerPath);
    const auto rc = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", reinterpret_cast<LPCWSTR>(file.utf16()),
                      reinterpret_cast<LPCWSTR>(params.utf16()), nullptr, SW_SHOWNORMAL));
    if (rc <= 32) {
        error = QString("Could not start the update installer (error %1).").arg(rc);
        return false;
    }
    return true;
}

bool relaunchAfterExit(QString &error)
{
    /* PowerShell waits for this process, then starts Winnow.exe again.  Single quotes
       are a literal string in PowerShell; a quote inside the path is doubled. */
    clearTestEnvironment();
    QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    exe.replace("'", "''");
    const QString cmd = QString("Wait-Process -Id %1 -ErrorAction SilentlyContinue; "
                                "Start-Process -FilePath '%2'")
                            .arg(QCoreApplication::applicationPid()).arg(exe);
    const QStringList args = {"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden",
                              "-Command", cmd};
    if (!QProcess::startDetached("powershell.exe", args)) {
        error = "Could not start the helper that reopens Winnow.";
        return false;
    }
    return true;
}

#elif defined(Q_OS_LINUX)

/* The AppImage this process was started from. The AppImage runtime sets APPIMAGE to its
   absolute path; a build-tree or distro-installed Winnow has none. */
static QString runningAppImage()
{
    return qEnvironmentVariable("APPIMAGE");
}

/* Set by prepare() for launchFinisher(), which runs after it on the GUI thread. */
static QString stagedAppImage;      // <dir of the running AppImage>/.Winnow-update.AppImage

bool canInstallInPlace(QString *reason)
{
    auto no = [reason](const QString &why) { if (reason) *reason = why; return false; };

    const QString image = runningAppImage();
    if (image.isEmpty() || !QFileInfo::exists(image))
        return no("Winnow is not running as an AppImage.");
    const QFileInfo imageInfo(image);
    const QFileInfo dirInfo(imageInfo.absolutePath());
    if (!dirInfo.isWritable() || !imageInfo.isWritable())
        return no("You do not have permission to change " + dirInfo.absoluteFilePath() + ".");
    return true;
}

bool prepare(const QString &installerPath, QString &error)
{
    /* Staged BESIDE the running AppImage, so the finisher's swap is a rename on one file
       system rather than a copy that could be cut short. The download has already been
       checked against the release's SHA-256. */
    stagedAppImage.clear();
    const QString staged =
        QDir(QFileInfo(runningAppImage()).absolutePath()).filePath(".Winnow-update.AppImage");
    QFile::remove(staged);
    if (!QFile::copy(installerPath, staged)) {
        error = "Could not copy the update to " + QFileInfo(staged).absolutePath() + ".";
        return false;
    }
    QFile::setPermissions(staged, QFile::permissions(staged) | QFile::ExeOwner
                                  | QFile::ExeGroup | QFile::ExeOther);
    stagedAppImage = staged;
    return true;
}

/*
    Args: $1 pid to wait for, $2 staged AppImage, $3 running (old) AppImage, $4 download.
    The new version takes the old one's path, so a launcher or desktop entry pointing at
    it keeps working. The old one goes to the Trash (gio), else is kept as <name>.previous:
    nothing is deleted. The relaunch drops the variables the old AppImage's runtime set,
    which would otherwise point the new one at an unmounted directory.
*/
static const char *kFinisherScript = R"SH(#!/bin/sh
pid="$1"; staged="$2"; old="$3"; download="$4"
echo "=== $(date) install $staged over $old"
while kill -0 "$pid" 2>/dev/null; do sleep 0.5; done

launch() {
    env -u APPIMAGE -u APPDIR -u ARGV0 -u OWD -u LD_LIBRARY_PATH -u QT_PLUGIN_PATH \
        setsid "$1" >/dev/null 2>&1 &
}

aside="$old.previous"
if ! mv -f "$old" "$aside"; then
    echo "FAILED: could not move $old aside"
    rm -f "$staged"
    launch "$old"
    exit 1
fi
if ! mv "$staged" "$old"; then
    echo "FAILED: could not move the new version into place"
    mv "$aside" "$old"
    launch "$old"
    exit 1
fi
if command -v gio >/dev/null 2>&1 && gio trash "$aside" 2>/dev/null; then
    echo "previous version moved to the Trash"
else
    echo "kept the previous version at $aside"
fi

echo "installed; launching"
launch "$old"
rm -f "$download"
exit 0
)SH";

bool launchFinisher(const QString &installerPath, QString &error)
{
    if (stagedAppImage.isEmpty()) {
        error = "The update was not prepared.";
        return false;
    }
    const QString scriptPath = QDir(updateDir()).filePath("install.sh");
    QFile f(scriptPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        error = "Could not write " + scriptPath;
        return false;
    }
    f.write(kFinisherScript);
    f.close();

    clearTestEnvironment();
    const QString log = QDir(updateDir()).filePath("install.log");
    const QString cmd = QString("/bin/sh \"$0\" \"$@\" >>\"%1\" 2>&1").arg(log);
    const QStringList args = {"-c", cmd, scriptPath,
                              QString::number(QCoreApplication::applicationPid()),
                              stagedAppImage, runningAppImage(), installerPath};
    if (!QProcess::startDetached("/bin/sh", args)) {
        error = "Could not start the update installer.";
        return false;
    }
    return true;
}

bool relaunchAfterExit(QString &error)
{
    /* $1 pid to wait for, $2 the AppImage (or the executable of a build-tree / distro
       copy).  As in kFinisherScript, the old AppImage runtime's variables are dropped,
       or the new copy would look for its files in a directory that is unmounted. */
    clearTestEnvironment();
    QString target = runningAppImage();
    if (target.isEmpty()) target = QCoreApplication::applicationFilePath();
    const QString script =
        "while kill -0 \"$1\" 2>/dev/null; do sleep 0.2; done; "
        "env -u APPIMAGE -u APPDIR -u ARGV0 -u OWD -u LD_LIBRARY_PATH -u QT_PLUGIN_PATH "
        "setsid \"$2\" >/dev/null 2>&1 &";
    const QStringList args = {"-c", script, "sh",
                              QString::number(QCoreApplication::applicationPid()), target};
    if (!QProcess::startDetached("/bin/sh", args)) {
        error = "Could not start the helper that reopens Winnow.";
        return false;
    }
    return true;
}

#else

bool canInstallInPlace(QString *reason)
{
    if (reason) *reason = "Automatic install is not supported on this platform.";
    return false;
}
bool prepare(const QString &, QString &error) { error = "Not supported."; return false; }
bool launchFinisher(const QString &, QString &error) { error = "Not supported."; return false; }
bool relaunchAfterExit(QString &error) { error = "Not supported."; return false; }

#endif

} // namespace AppInstaller
