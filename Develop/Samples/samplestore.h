#ifndef SAMPLESTORE_H
#define SAMPLESTORE_H

#include "Develop/Samples/colorsample.h"

/*
    A photo's sample points in its own XMP sidecar, one attribute:

        winnow:Samples="<ColorSampling::encode>"

    Beside the recipe (winnow:Develop), never in it: a point changes no pixel, so it must
    not make the photo a developed one nor rebuild its previews. A version has no sidecar
    and shares its master's points: src is always the FILE (VersionKey::sourceOf).

    Write holds FileOps::sidecarLock for the read-modify-write, like every sidecar writer.
*/
namespace SampleStore {

QVector<ColorSample> Read(const QString &src);

/* No points removes the attribute. False when the sidecar cannot be written (a read-only
   folder, a symlink), with why in *reason, for the user. */
bool Write(const QString &src, const QVector<ColorSample> &points,
           QString *reason = nullptr);

}  // namespace SampleStore

#endif // SAMPLESTORE_H
