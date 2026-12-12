#ifndef GPS_H
#define GPS_H
#include <QtCore>
#include "Metadata/ifd.h"
#include "Utilities/utilities.h"

class GPS
{
public:
    GPS();
    /* T is QFile or QBuffer (explicitly instantiated in gps.cpp): a QBuffer for Exif
       that was unpacked into memory, such as a JPEG XL brob box. */
    template<typename T>
    QString decode(T &file,
                   QHash<uint, IFDData> &ifdDataHash,
                   bool isBigEnd,
                   int offset = 0);
    QHash<quint32, QString> hash;
private:
    Utilities u;
};

#endif // GPS_H
