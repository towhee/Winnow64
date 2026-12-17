#ifndef DIRLISTING_H
#define DIRLISTING_H

#include <QDateTime>
#include <QList>
#include <QString>

/*
    A FOLDER'S FILES WITH THEIR SIZES AND DATES, IN ONE ENUMERATION -- the way Finder and
    Explorer read a folder, and the only fast way over the network.

    QDir::entryList, then a QFileInfo per file, costs one stat per file. Locally that is
    microseconds. Over SMB each is a round trip to the server: measured 2026-12-16 on a
    3,034-image folder of MacBookProRetina's Pictures share, from Quark:

        stat per file (lstat, QFileInfo::size)      21,000 ms
        QDir::entryList (names only)                 1,260 ms
        getattrlistbulk (names + size + dates)         305 ms

    and DataModel::addFolder, on the GUI thread, needed two or three stats per image (the
    file, then its sidecar), close to a minute of frozen window for that one folder.

        macOS    getattrlistbulk: name, type, created, modified, mode, flags, the
                 caller's access, size -- all packed by the file system in one call.
        Windows  FindFirstFileExW / FindNextFileW (FIND_FIRST_EX_LARGE_FETCH): name,
                 attributes, times and size come with each entry.
        Linux    no bulk call: readdir, then a stat per file (QFileInfo), so a CIFS or
                 NFS folder costs what it did before. Still correct; not faster.

    Files only, as QDir::Files lists them: no folders, no hidden files (a dot name, macOS
    UF_HIDDEN, the Windows hidden or system attribute). A symbolic link is followed with
    one stat, as QDir would. read() sets *ok false when the folder cannot be read.
*/

namespace DirListing {

struct Entry {
    QString name;               // file name, no folder
    qint64 size = 0;
    QDateTime created;
    QDateTime modified;
    uint permissions = 0;       // QFileDevice::Permissions bits, as QFileInfo gives them
    bool dataless = false;      // its bytes are in the cloud (Utilities/cloudroots.h)
    /*  NOT SET BY read(): the caller's answer to "has it a sidecar", made from the same
        listing (DataModel::addFolder) so it costs no stat either. */
    bool hasSidecar = false;
};

QList<Entry> read(const QString &folder, bool *ok = nullptr);

/*  Every name in the folder, folders and hidden files included: what a sidecar lookup
    is answered from: filled during read() when allNames is given. */
QList<Entry> read(const QString &folder, QStringList *allNames, bool *ok);

} // namespace DirListing

#endif // DIRLISTING_H
