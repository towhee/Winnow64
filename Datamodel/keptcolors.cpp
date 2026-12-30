#include "Datamodel/keptcolors.h"
#include "Datamodel/userdb.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

/*  See the header. */

namespace { QString lastError; }

namespace KeptColors {

QList<Kept> All()
{
    QList<Kept> out;
    QSqlDatabase d = UserDb::instance().db();
    if (!d.isOpen()) return out;
    QSqlQuery q(d);
    q.setForwardOnly(true);
    if (!q.exec("SELECT id, r, g, b FROM kept_color ORDER BY id")) {
        lastError = q.lastError().text();
        return out;
    }
    while (q.next()) {
        Kept k;
        k.id = q.value(0).toLongLong();
        for (int c = 0; c < 3; ++c) k.rgb[c] = q.value(c + 1).toFloat();
        out << k;
    }
    return out;
}

qint64 Add(const float rgb[3])
{
    QSqlDatabase d = UserDb::instance().db();
    if (!d.isOpen()) {
        lastError = UserDb::instance().unavailableReason();
        return 0;
    }
    QSqlQuery q(d);
    q.prepare("INSERT INTO kept_color (r, g, b, added) VALUES (?, ?, ?, ?)");
    for (int c = 0; c < 3; ++c) q.addBindValue(double(rgb[c]));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    if (!q.exec()) {
        lastError = q.lastError().text();
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool Remove(qint64 id)
{
    QSqlDatabase d = UserDb::instance().db();
    if (!d.isOpen()) {
        lastError = UserDb::instance().unavailableReason();
        return false;
    }
    QSqlQuery q(d);
    q.prepare("DELETE FROM kept_color WHERE id = ?");
    q.addBindValue(id);
    if (!q.exec()) {
        lastError = q.lastError().text();
        return false;
    }
    return true;
}

QString LastError()
{
    return lastError;
}

}   // namespace KeptColors
