#ifndef KEPTCOLORS_H
#define KEPTCOLORS_H

#include <QList>
#include <QString>

/*
    KEPT COLORS -- the palette of sampled colors the user chose to keep, the same for
    every photo (Develop/Samples/colorsamples.h). userdata.db schema 8
    (Datamodel/userdb.h), table kept_color: the user made it, so it is not in the
    rebuildable index.

    Colors are sRGB-encoded, 0 to 1. Every write is immediate; a failure returns 0 or
    false with the reason in LastError(). GUI thread only.
*/
namespace KeptColors {

struct Kept
{
    qint64 id = 0;
    float rgb[3] = {0.0f, 0.0f, 0.0f};
};

QList<Kept> All();                      // in the order they were kept
qint64 Add(const float rgb[3]);         // its id, 0 = failed
bool Remove(qint64 id);
QString LastError();

}   // namespace KeptColors

#endif // KEPTCOLORS_H
