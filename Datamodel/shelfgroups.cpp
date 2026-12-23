#include "Datamodel/shelfgroups.h"
#include "Datamodel/userdb.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

/*  See the header. */

namespace {

QString lastError;

/*  One statement with its bound values; false (and lastError) on failure. */
bool exec(const char *sql, const QVariantList &binds)
{
    QSqlDatabase d = UserDb::instance().db();
    if (!d.isOpen()) {
        lastError = UserDb::instance().unavailableReason();
        return false;
    }
    QSqlQuery q(d);
    q.prepare(sql);
    for (const QVariant &v : binds) q.addBindValue(v);
    if (!q.exec()) {
        lastError = q.lastError().text();
        return false;
    }
    return true;
}

}   // namespace

namespace ShelfGroups {

bool Available(QString *reason)
{
    if (UserDb::instance().db().isOpen()) return true;
    if (reason) *reason = UserDb::instance().unavailableReason();
    return false;
}

QList<Group> All()
{
    QList<Group> out;
    QSqlDatabase d = UserDb::instance().db();
    if (!d.isOpen()) return out;
    QSqlQuery q(d);
    q.setForwardOnly(true);
    if (!q.exec("SELECT name, keywords FROM shelf_group ORDER BY name COLLATE NOCASE")) {
        lastError = q.lastError().text();
        return out;
    }
    while (q.next()) {
        Group g;
        g.name = q.value(0).toString();
        g.paths = q.value(1).toString().split('\n', Qt::SkipEmptyParts);
        out << g;
    }
    return out;
}

bool Save(const QString &name, const QStringList &paths)
{
    if (name.trimmed().isEmpty()) return false;
    /*  A NEW GROUP STARTS EMPTY. Joining no paths gives a NULL string, which binds as SQL
        NULL and fails the column's NOT NULL: bind an empty string instead. */
    const QString keywords = paths.isEmpty() ? QString("") : paths.join('\n');
    /*  REPLACE on the NOCASE key: saving "herons" over "Herons" keeps one row, under the
        spelling just given. */
    return exec("INSERT OR REPLACE INTO shelf_group (name, keywords, modified) "
                "VALUES (?, ?, ?)",
                {name.trimmed(), keywords, QDateTime::currentSecsSinceEpoch()});
}

bool Rename(const QString &from, const QString &to)
{
    if (from.isEmpty() || to.trimmed().isEmpty()) return false;
    return exec("UPDATE shelf_group SET name = ?, modified = ? WHERE name = ?",
                {to.trimmed(), QDateTime::currentSecsSinceEpoch(), from});
}

bool Remove(const QString &name)
{
    return exec("DELETE FROM shelf_group WHERE name = ?", {name});
}

bool RemoveAll()
{
    return exec("DELETE FROM shelf_group", {});
}

QString LastError()
{
    return lastError;
}

}   // namespace ShelfGroups
