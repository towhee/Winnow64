#include "Datamodel/emptyfolders.h"
#include "Datamodel/userdb.h"
#include "Main/global.h"
#include "Utilities/foldertree.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFileInfo>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QVariant>

/*  See the header. */

namespace {

bool opened = false;
QSet<QString> paths;

bool onGuiThread()
{
    return qApp && QThread::currentThread() == qApp->thread();
}

template <typename F> void onGui(F f)
{
    if (onGuiThread()) f();
    else if (qApp) QMetaObject::invokeMethod(qApp, f, Qt::QueuedConnection);
}

/*  One statement, bound to path. A failure is logged (deduplicated): the folder stays
    in the session's tree, only the next start would not list it. */
void exec(const char *sql, const QString &path)
{
    QSqlDatabase d = UserDb::instance().db();
    if (!d.isOpen()) return;
    QSqlQuery q(d);
    q.prepare(sql);
    q.addBindValue(path);
    if (!q.exec())
        G::issueDedup("Warning", "Saving the Library's empty folders failed: " +
                      q.lastError().text(), "EmptyFolders");
}

}   // namespace

namespace EmptyFolders {

void Open()
{
    if (opened) return;
    opened = true;
    paths.clear();
    QSqlDatabase d = UserDb::instance().db();
    if (!d.isOpen()) {
        qWarning() << "EmptyFolders::Open: new empty folders will not be remembered:"
                   << UserDb::instance().unavailableReason();
        return;
    }
    QSqlQuery q(d);
    q.setForwardOnly(true);
    if (!q.exec("SELECT path FROM empty_folder")) return;
    QStringList gone;
    while (q.next()) {
        const QString p = q.value(0).toString();
        if (QFileInfo(p).isDir()) { paths.insert(p); continue; }
        /*  Gone, or on a drive that is not connected. Its parent being there says the
            drive is, so the folder itself was deleted. */
        if (QFileInfo(FolderTree::parentOf(p)).isDir()) gone << p;
        else paths.insert(p);
    }
    q.finish();
    for (const QString &p : std::as_const(gone))
        exec("DELETE FROM empty_folder WHERE path = ?", p);
}

bool IsOpen()
{
    return opened;
}

void Close()
{
    opened = false;
    paths.clear();
}

QStringList Paths()
{
    return QStringList(paths.cbegin(), paths.cend());
}

void Add(const QString &path)
{
    const QString p = FolderTree::normalize(path);
    if (!opened || p.isEmpty() || !onGuiThread() || paths.contains(p)) return;
    paths.insert(p);
    exec("INSERT OR IGNORE INTO empty_folder (path) VALUES (?)", p);
}

void Remove(const QString &path)
{
    const QString p = FolderTree::normalize(path);
    if (!opened || p.isEmpty() || !onGuiThread() || !paths.remove(p)) return;
    exec("DELETE FROM empty_folder WHERE path = ?", p);
}

void OnFolderDeleted(const QString &folder)
{
    onGui([folder] {
        const QString f = FolderTree::normalize(folder);
        if (!opened || f.isEmpty()) return;
        QStringList gone;
        for (const QString &p : std::as_const(paths))
            if (FolderTree::isAtOrUnder(p, f)) gone << p;
        for (const QString &p : std::as_const(gone)) Remove(p);
    });
}

void OnFolderMoved(const QString &from, const QString &to)
{
    onGui([from, to] {
        const QString f = FolderTree::normalize(from);
        const QString t = FolderTree::normalize(to);
        if (!opened || f.isEmpty() || t.isEmpty() || f == t) return;
        QStringList moving;
        for (const QString &p : std::as_const(paths))
            if (FolderTree::isAtOrUnder(p, f)) moving << p;
        for (const QString &p : std::as_const(moving)) {
            Remove(p);
            Add(t + p.mid(f.size()));
        }
    });
}

}   // namespace EmptyFolders
