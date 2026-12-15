#ifndef USBUTIL_H
#define USBUTIL_H

#include <QtWidgets>

#if defined(Q_OS_WIN)
#include <windows.h>        // must precede <ioapiset.h> so winnt.h sees the target arch
#include <ioapiset.h>
#include <tchar.h>
#endif

class UsbUtil final
{
public:
    /*  why (optional) receives a short reason the user can read when the eject fails:
        the program holding the drive, or the system's own words. */
    static bool eject(QString driveName, QString *why = nullptr);
    static QStringList dcimCards();
    static bool isMemCardWithDCIM(const QString &rootPath);
    static bool isEjectable(const QString &rootPath);
    static bool isRemovable(const QString &rootPath);
private:
    static bool isValid(const QStorageInfo &storage);
};

#endif // USBUTIL_H
