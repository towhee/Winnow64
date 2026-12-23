#ifndef SHELFGROUPS_H
#define SHELFGROUPS_H

#include <QList>
#include <QString>
#include <QStringList>

/*
    KEYWORD SHELF GROUPS -- named sets of keywords the Keywords dock's Shelf can be filled
    from in one pick (Views/keywordshelf.h). userdata.db schema 7 (Datamodel/userdb.h),
    table shelf_group: one row per group, its keyword paths joined by newlines.

    WHY userdata.db. A group is something the user made, so it lives with the other
    user work and never in the rebuildable index. (The shelf's current contents are a
    scratchpad and stay in QSettings.)

    NAMES ARE UNIQUE IGNORING CASE (COLLATE NOCASE), as the user reads them.

    Every write is immediate and reports failure by returning false, with the reason in
    LastError(), so the shelf can tell the user. GUI thread only.
*/
namespace ShelfGroups {

struct Group
{
    QString name;
    QStringList paths;
};

/*  The database is usable; otherwise *reason says why (for a disabled control's tip). */
bool Available(QString *reason = nullptr);

/*  Every group, by name (case ignored). Empty if the database is unavailable. */
QList<Group> All();

/*  Insert or replace the group called name. paths may be empty (a new group). */
bool Save(const QString &name, const QStringList &paths);
bool Rename(const QString &from, const QString &to);
bool Remove(const QString &name);
bool RemoveAll();

QString LastError();

}   // namespace ShelfGroups

#endif // SHELFGROUPS_H
