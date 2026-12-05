#ifndef CREATEDDATE_H
#define CREATEDDATE_H

#include <QDateTime>
#include <QRegularExpression>
#include <QString>

/*
    The capture ("Created") date as the user edits it in the Metadata panel, and as it is
    kept in XMP (exif:DateTimeOriginal). Header-only and Qt Core only, so the parsers'
    free-function header (Metadata/xmpapply.h), the panel and the unit test can share it.

    WALL CLOCK, NOT AN INSTANT. A camera records the local time with no zone, and so does
    every QDateTime Winnow holds for it (Catalog::wallClockSecs). An XMP date that carries
    an offset ("2005-10-11T15:24:19-07:00", as Lightroom writes it) keeps its digits and
    drops the offset; converting it would move the picture by the offset.

    THE ORIGINAL. ImageMetadata::_createdDate is the date the image itself records (EXIF,
    MakerNote, QuickTime), and ImageMetadata::createdDate is what Winnow shows: the XMP
    date when there is one that differs. The two differing is what "edited" means -- the
    red '*' on Created* in the Metadata panel. Compared to the second: an XMP copy that
    merely adds or drops the subseconds is not an edit.
*/
namespace CreatedDate {

/* An XMP date: "yyyy-MM-ddThh:mm:ss", with optional fraction and zone, or a shorter
   prefix of it ("yyyy", "yyyy-MM", "yyyy-MM-dd", "yyyy-MM-ddThh:mm"). Invalid when blank
   or unreadable. */
inline QDateTime fromXmp(const QString &text)
{
    QString s = text.trimmed();
    if (s.isEmpty()) return QDateTime();
    // drop the zone: the digits are the wall clock
    static const QRegularExpression zone("(Z|[+-]\\d\\d:?\\d\\d)$");
    if (s.size() > 10) s.remove(zone);
    QDateTime dt = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!dt.isValid()) dt = QDateTime::fromString(s, Qt::ISODate);
    if (!dt.isValid()) {
        // a date-only or partial value ("2005", "2005-10", "2005-10-11")
        QDate d = QDate::fromString(s, "yyyy-MM-dd");
        if (!d.isValid()) d = QDate::fromString(s, "yyyy-MM");
        if (!d.isValid()) d = QDate::fromString(s, "yyyy");
        if (d.isValid()) dt = QDateTime(d, QTime(0, 0));
    }
    if (!dt.isValid()) return QDateTime();
    return QDateTime(dt.date(), dt.time());          // local, zone dropped
}

/* As written to exif:DateTimeOriginal: no zone (the camera recorded none). */
inline QString toXmp(const QDateTime &dt)
{
    return dt.isValid() ? dt.toString("yyyy-MM-ddThh:mm:ss") : QString();
}

/* As the Metadata panel shows it and the user types it. */
inline QString toText(const QDateTime &dt)
{
    return dt.isValid() ? dt.toString("yyyy-MM-dd hh:mm:ss") : QString();
}

/*
    What the user typed in the Metadata panel, "YYYY-MM-DD HH:mm:ss" or any leading part
    of it. The missing part is the START of the period named: "1997-10" is
    1997-10-01 00:00:00 and "1997-10-05 14" is 1997-10-05 14:00:00. Separators may be
    '-', ':', '/', '.', 'T' or spaces; a part may be one digit ("1997-1-5"). Invalid when
    it is not a date (a month of 13, a 30th of February, letters).
*/
inline QDateTime fromUserText(const QString &text)
{
    static const QRegularExpression re(
        "^\\s*(\\d{4})"
        "(?:[-/.:\\s]+(\\d{1,2})"
        "(?:[-/.:\\s]+(\\d{1,2})"
        "(?:(?:[T\\s]+|[-/.:]+)(\\d{1,2})"
        "(?:[-/.:\\s]+(\\d{1,2})"
        "(?:[-/.:\\s]+(\\d{1,2}))?)?)?)?)?\\s*$");
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch()) return QDateTime();
    auto part = [&](int i, int start) {
        return m.captured(i).isEmpty() ? start : m.captured(i).toInt();
    };
    const QDate d(part(1, 0), part(2, 1), part(3, 1));
    const QTime t(part(4, 0), part(5, 0), part(6, 0));
    if (!d.isValid() || !t.isValid()) return QDateTime();
    return QDateTime(d, t);
}

/* Different to the second (subseconds ignored). An invalid date differs from a valid one;
   two invalid dates do not differ. */
inline bool differs(const QDateTime &a, const QDateTime &b)
{
    if (a.isValid() != b.isValid()) return true;
    if (!a.isValid()) return false;
    return toText(a) != toText(b);
}

} // namespace CreatedDate

#endif // CREATEDDATE_H
