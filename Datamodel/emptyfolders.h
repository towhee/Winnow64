#ifndef EMPTYFOLDERS_H
#define EMPTYFOLDERS_H

#include <QStringList>

/*
    EMPTY FOLDERS MADE IN THE LIBRARY -- Filters > Folders "New folder inside..."
    (MW::newLibraryFolder). userdata.db schema 6 (Datamodel/userdb.h), table
    empty_folder: one normalized folder path (Utilities/foldertree.h) per row.

    WHY IT IS STORED. The Folders tree is built from the folders that hold images, so a
    folder made to drag images into would vanish at the next start while still empty.
    The user made it, so it is user work and lives in userdata.db, not the index.

    A FOLDER THAT HAS SINCE FILLED STAYS LISTED: harmless (it is in the tree anyway)
    and it keeps its row if its images are moved out again. Open drops an entry whose
    drive is mounted but whose folder is gone (deleted outside Winnow); one on an
    unplugged drive (its parent missing too) is kept for when the drive is back. Winnow's own folder renames,
    moves and deletes follow through FileOps (OnFolderMoved, OnFolderDeleted).

    WRITES ARE IMMEDIATE: one per user action, so no batching. GUI THREAD; the FileOps
    notifications hop to it. Nothing happens until Open: MW opens it at startup except
    in test mode.
*/
namespace EmptyFolders {

void Open();
bool IsOpen();
void Close();

QStringList Paths();
void Add(const QString &path);
void Remove(const QString &path);

void OnFolderDeleted(const QString &folder);
void OnFolderMoved(const QString &from, const QString &to);

}   // namespace EmptyFolders

#endif // EMPTYFOLDERS_H
