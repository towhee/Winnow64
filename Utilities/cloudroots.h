#ifndef CLOUDROOTS_H
#define CLOUDROOTS_H

#include <QString>
#include <QList>

/*
    CLOUD DRIVES: WHERE THEY ARE, WHAT TO CALL THEM, AND WHETHER A FILE IS REALLY HERE.

    iCloud Drive, OneDrive, Dropbox and Google Drive are ordinary local folders, so
    Winnow can browse them like any other. Two things make them different.

    THEY ARE HIDDEN. On macOS they live under ~/Library, which the Folders tree hides:
        iCloud Drive   ~/Library/Mobile Documents/com~apple~CloudDocs
        the rest       ~/Library/CloudStorage/<Provider>-<account>
    discover() finds them so the tree can show each one as a top-level row beside "/"
    (File/fsroots.h). On Windows they sit in the user profile, found from the
    OneDrive environment variables, Dropbox's info.json and the iCloudDrive folder.
    Linux has no native providers: discover() returns nothing there.

    THEIR FILES MAY BE PLACEHOLDERS. With "optimize storage" a file is listed with its
    real size and dates, but its bytes are still in the cloud: a DATALESS file. Every
    stat answer is local (exists, size, dates, permissions; measured: listing a
    folder of 27 placeholders and reading every QFileInfo field leaves all 27
    dataless). OPENING THE FILE IS WHAT DOWNLOADS IT, and the open or the first read
    blocks until the whole file has arrived. Winnow never reads a dataless file in
    the background -- a folder of raw files would download gigabytes and stall every
    reader thread -- and downloads one only when the user opens it
    (File/clouddownload.h). isDataless() is the one test every reader asks.
        macOS     stat st_flags & SF_DATALESS (lstat: a link is not followed)
        Windows   FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS / RECALL_ON_OPEN / OFFLINE
        Linux     never

    The roots list is cached because providerOf() is asked per file. refresh() runs it
    again: when the Folders tree is refreshed, and when the app becomes active, so a
    provider installed or signed out while Winnow runs is noticed.
*/
namespace CloudRoots
{
    struct Root {
        QString path;       // absolute, no trailing separator
        QString name;       // shown in the Folders tree: "OneDrive", "iCloud Drive"
        QString provider;   // for messages: "downloading from <provider>"
    };

    /*  The cloud roots on this machine, in the order the tree shows them. Cached:
        the first call discovers, refresh() discovers again. Thread-safe. */
    QList<Root> roots();
    /*  Discover again. Returns true if the list changed. */
    bool refresh();

    /*  The provider whose root holds path ("OneDrive"), or empty when path is not in
        a cloud root. */
    QString providerOf(const QString &path);
    bool isInCloudRoot(const QString &path);
    /*  The root that holds path (path empty when none): what the Library's Filters
        Folders category files a cloud folder under, as it files the others under their
        drive. */
    Root rootOf(const QString &path);

    /*  True when path's bytes are not on this machine: opening it would download it.
        One stat; false for a missing file, a directory that is local, and on Linux. */
    bool isDataless(const QString &path);

    /* Pure helpers, exposed for tests. */
    /*  The display name and provider for a ~/Library/CloudStorage folder name:
        "OneDrive-Personal" -> {"OneDrive", "OneDrive"},
        "OneDrive-Contoso" -> {"OneDrive - Contoso", "OneDrive"},
        "GoogleDrive-me@gmail.com" -> {"Google Drive", "Google Drive"}. */
    Root rootForStorageFolder(const QString &folderPath);
    /*  Two roots of one provider ("Google Drive" twice, for two accounts) get the
        account appended so the tree's rows can be told apart. */
    void disambiguate(QList<Root> &roots);
    QString providerOf(const QString &path, const QList<Root> &roots);
    Root rootOf(const QString &path, const QList<Root> &roots);
}

#endif // CLOUDROOTS_H
