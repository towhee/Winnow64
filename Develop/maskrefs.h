#ifndef MASKREFS_H
#define MASKREFS_H

/*
    Everything the mask stores hold for one photo, forgotten in one place.

    Range, Subject, Sky, Depth, Lighting, Object (with Segmenter, People and Custom) and
    Refine Edge each keep a map made from the DEVELOPED PHOTO AS THE USER SEES IT, turned
    upright. When those pixels move, by a rotation or by a lens profile, every one of
    them is in the wrong place, for a raw as much as for a JPEG: a raw's own pixels stay
    as the sensor gave them, but its maps were never in that frame.

    One list, so a new kind of map is added once and cannot be missed by one of the two
    events. What MW keeps beside the stores (encoded photos, which photo was built last)
    is MW::dropMaskReferences, which starts here. Other photos' maps are left alone: some
    take ten seconds to make. Header-only.
*/

#include "Develop/depthmask.h"
#include "Develop/edgematte.h"
#include "Develop/lightmask.h"
#include "Develop/objectmask.h"
#include "Develop/rangemask.h"
#include "Develop/skymask.h"
#include "Develop/subjectmask.h"

namespace MaskRefs {

inline void drop(const QString &path)
{
    { QMutexLocker lk(&RangeMask::refMutex());   RangeMask::refStore().remove(path); }
    { QMutexLocker lk(&SubjectMask::refMutex()); SubjectMask::refStore().remove(path); }
    { QMutexLocker lk(&SkyMask::refMutex());     SkyMask::refStore().remove(path); }
    { QMutexLocker lk(&DepthMask::refMutex());   DepthMask::refStore().remove(path); }
    { QMutexLocker lk(&LightMask::refMutex());   LightMask::refStore().remove(path); }
    /* Keyed "path|...": one photo can have several. */
    const QString mine = path + '|';
    {
        QMutexLocker lk(&ObjectMask::refMutex());
        ObjectMask::refStore().removeIf(
            [&mine](const auto &it) { return it.key().startsWith(mine); });
    }
    EdgeMatte::drop(mine);
}

} // namespace MaskRefs

#endif // MASKREFS_H
