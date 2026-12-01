#ifndef PROFILEWB_H
#define PROFILEWB_H

#include <memory>
#include <QString>

#include "Develop/cameraprofilestore.h"
#include "Develop/whitebalance.h"
#include "Develop/workingimage.h"

/*
    THE WHITE-BALANCE SOLVES AGAINST THE RENDER'S PROFILE: the dropper, the skin dropper
    and Auto solve against the camera PROFILE the render uses -- Winnow Standard's
    synthesised one (CameraProfileStore::winnowStandard) or a DCP. Under a profile the
    white balance is inside the profile's matrix, so only the profile's own answer makes
    the sample render neutral (or onto the skin line).

    One gate, so the four call sites (dropper, skin dropper, Auto button, a preset's
    Auto) cannot disagree on when it applies. Each falls back to the built-in solve when
    there is no profile (a camera with no matrix) or the profile's solve fails.
*/
namespace ProfileWb {

/* The profile the render attaches (WorkingImageCache::AttachProfile), or nullptr when
   the image is not camera-native or has none. profileName = scope 0's
   EditParams::cameraProfile. */
inline std::shared_ptr<const Dcp::Profile> profileFor(const WorkingImage &w,
                                                      const QString &profileName)
{
    if (!w.cam.valid || w.space != ColorSpaceMath::ColorSpace::CameraNative)
        return nullptr;
    return CameraProfileStore::instance().resolve(w.cam, profileName);
}

inline bool autoWhiteBalance(const WorkingImage &w, const QString &profileName,
                             float &kelvin, float &tint)
{
    if (const auto p = profileFor(w, profileName))
        if (WhiteBalance::autoWhiteBalanceProfile(*p, w, kelvin, tint)) return true;
    return WhiteBalance::autoWhiteBalance(w, kelvin, tint);
}

} // namespace ProfileWb

#endif // PROFILEWB_H
