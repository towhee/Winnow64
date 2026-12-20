#include "Utilities/dirlisting.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>

#if defined(Q_OS_MAC)
#include <sys/attr.h>
#include <sys/stat.h>
#include <sys/vnode.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#elif defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_LINUX)
#include <dirent.h>
#include <cstring>
#endif

namespace {

/*  One file the bulk call could not describe (a link, an odd entry): a stat, as QDir
    would have done. False when it is not a visible file. */
bool fromFileInfo(const QString &folder, const QString &name, DirListing::Entry &e)
{
    const QFileInfo fi(folder + "/" + name);
    if (!fi.isFile() || fi.isHidden()) return false;
    e.name = name;
    e.size = fi.size();
    e.created = fi.birthTime();
    e.modified = fi.lastModified();
    e.permissions = uint(fi.permissions());
    return true;
}

} // namespace

namespace DirListing {

QList<Entry> read(const QString &folder, bool *ok)
{
    return read(folder, nullptr, ok);
}

#if defined(Q_OS_MAC)

QList<Entry> read(const QString &folder, QStringList *allNames, bool *ok)
{
    QList<Entry> out;
    if (ok) *ok = false;
    const int fd = open(QFile::encodeName(folder).constData(), O_RDONLY | O_DIRECTORY);
    if (fd < 0) return out;

    attrlist al;
    memset(&al, 0, sizeof al);
    al.bitmapcount = ATTR_BIT_MAP_COUNT;
    /*  Packed in bit order, each 4-byte aligned; FSOPT_PACK_INVAL_ATTRS keeps the layout
        fixed for entries that lack one (a folder has no data length). */
    al.commonattr = ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_NAME | ATTR_CMN_OBJTYPE
                  | ATTR_CMN_CRTIME | ATTR_CMN_MODTIME | ATTR_CMN_ACCESSMASK
                  | ATTR_CMN_FLAGS | ATTR_CMN_USERACCESS;
    al.fileattr = ATTR_FILE_DATALENGTH;

    static constexpr size_t kBuf = 256 * 1024;
    QByteArray buf(int(kBuf), Qt::Uninitialized);
    bool failed = false;
    for (;;) {
        const int n = getattrlistbulk(fd, &al, buf.data(), kBuf, FSOPT_PACK_INVAL_ATTRS);
        if (n < 0) { failed = true; break; }
        if (n == 0) break;
        const char *p = buf.constData();
        for (int i = 0; i < n; ++i) {
            uint32_t len;
            memcpy(&len, p, 4);
            const char *q = p + 4;
            attribute_set_t returned;
            memcpy(&returned, q, sizeof returned);   q += sizeof returned;
            attrreference_t nameRef;
            memcpy(&nameRef, q, sizeof nameRef);
            const char *namePtr = q + nameRef.attr_dataoffset;
            q += sizeof nameRef;
            uint32_t type;      memcpy(&type, q, 4);            q += 4;
            timespec crt;       memcpy(&crt, q, sizeof crt);    q += sizeof crt;
            timespec mod;       memcpy(&mod, q, sizeof mod);    q += sizeof mod;
            uint32_t mode;      memcpy(&mode, q, 4);            q += 4;
            uint32_t flags;     memcpy(&flags, q, 4);           q += 4;
            uint32_t access;    memcpy(&access, q, 4);          q += 4;
            off_t size;         memcpy(&size, q, sizeof size);
            p += len;

            const QString name = QFile::decodeName(
                QByteArray(namePtr, int(qstrnlen(namePtr, nameRef.attr_length))));
            if (allNames) *allNames << name;
            if (type == VDIR) continue;
            if (name.startsWith('.') || (flags & UF_HIDDEN)) continue;
            Entry e;
            if (type == VLNK || type != VREG
                || !(returned.fileattr & ATTR_FILE_DATALENGTH)) {
                if (fromFileInfo(folder, name, e)) out << e;
                continue;
            }
            e.name = name;
            e.size = qint64(size);
            e.created = QDateTime::fromMSecsSinceEpoch(
                qint64(crt.tv_sec) * 1000 + crt.tv_nsec / 1000000);
            e.modified = QDateTime::fromMSecsSinceEpoch(
                qint64(mod.tv_sec) * 1000 + mod.tv_nsec / 1000000);
            uint perm = 0;
            if (mode & S_IRUSR) perm |= QFileDevice::ReadOwner;
            if (mode & S_IWUSR) perm |= QFileDevice::WriteOwner;
            if (mode & S_IXUSR) perm |= QFileDevice::ExeOwner;
            if (mode & S_IRGRP) perm |= QFileDevice::ReadGroup;
            if (mode & S_IWGRP) perm |= QFileDevice::WriteGroup;
            if (mode & S_IXGRP) perm |= QFileDevice::ExeGroup;
            if (mode & S_IROTH) perm |= QFileDevice::ReadOther;
            if (mode & S_IWOTH) perm |= QFileDevice::WriteOther;
            if (mode & S_IXOTH) perm |= QFileDevice::ExeOther;
            if (access & R_OK) perm |= QFileDevice::ReadUser;
            if (access & W_OK) perm |= QFileDevice::WriteUser;
            e.permissions = perm;
            e.dataless = (flags & SF_DATALESS) != 0;
            out << e;
        }
    }
    close(fd);
    if (ok) *ok = !failed;
    return out;
}

#elif defined(Q_OS_WIN)

QList<Entry> read(const QString &folder, QStringList *allNames, bool *ok)
{
    QList<Entry> out;
    if (ok) *ok = false;
    QString pattern = QDir::toNativeSeparators(folder);
    if (!pattern.endsWith('\\')) pattern += '\\';
    pattern += '*';
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(reinterpret_cast<const wchar_t *>(pattern.utf16()),
                                FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return out;
    auto toDate = [](const FILETIME &ft) {
        const qint64 t = (qint64(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        return QDateTime::fromMSecsSinceEpoch(t / 10000 - 11644473600000LL);
    };
    do {
        const QString name = QString::fromWCharArray(fd.cFileName);
        if (name == "." || name == "..") continue;
        if (allNames) *allNames << name;
        const DWORD a = fd.dwFileAttributes;
        if (a & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        if (name.startsWith('.')) continue;   // a dot name is hidden here too (see .h)
        Entry e;
        if (a & FILE_ATTRIBUTE_REPARSE_POINT) {
            if (fromFileInfo(folder, name, e)) out << e;
            continue;
        }
        e.name = name;
        e.size = (qint64(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        e.created = toDate(fd.ftCreationTime);
        e.modified = toDate(fd.ftLastWriteTime);
        uint perm = QFileDevice::ReadOwner | QFileDevice::ReadUser
                  | QFileDevice::ReadGroup | QFileDevice::ReadOther;
        if (!(a & FILE_ATTRIBUTE_READONLY))
            perm |= QFileDevice::WriteOwner | QFileDevice::WriteUser
                  | QFileDevice::WriteGroup | QFileDevice::WriteOther;
        e.permissions = perm;
        e.dataless = (a & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS
                           | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0;
        out << e;
    } while (FindNextFileW(h, &fd));
    const bool done = GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(h);
    if (ok) *ok = done;
    return out;
}

#elif defined(Q_OS_LINUX)

QList<Entry> read(const QString &folder, QStringList *allNames, bool *ok)
{
    QList<Entry> out;
    if (ok) *ok = false;
    DIR *d = opendir(QFile::encodeName(folder).constData());
    if (!d) return out;
    while (const dirent *de = readdir(d)) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        const QString name = QFile::decodeName(de->d_name);
        if (allNames) *allNames << name;
        if (de->d_type == DT_DIR || name.startsWith('.')) continue;
        Entry e;
        if (fromFileInfo(folder, name, e)) out << e;
    }
    closedir(d);
    if (ok) *ok = true;
    return out;
}

#endif

} // namespace DirListing
