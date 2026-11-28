#ifndef GREYCARDWB_H
#define GREYCARDWB_H

#include <memory>
#include <QString>

#include "Develop/cameraprofilestore.h"
#include "Develop/greycard.h"
#include "Develop/whitebalance.h"
#include "Develop/workingimage.h"

/*
    GREYCARD TRIAL C2, the white-balance SOLVES (Develop/greycard.h): with a trial active
    the dropper, the skin dropper and Auto solve against the camera PROFILE the render
    uses -- the trial's synthesised Winnow Standard, or a DCP -- instead of the built-in
    D65 chain. Under a profile the white balance is inside the profile's matrix, so only
    the profile's own answer makes the sample render neutral (or onto the skin line).

    One gate, so the four call sites (dropper, skin dropper, Auto button, a preset's
    Auto) cannot disagree on when it applies. Each falls back to the built-in solve when
    there is no profile or the profile's solve fails, which is today's behavior exactly.
*/
namespace GreycardWb {

/* The profile the render attaches (WorkingImageCache::AttachProfile), or nullptr when no
   trial is active or the image is not camera-native. profileName = scope 0's
   EditParams::cameraProfile. */
inline std::shared_ptr<const Dcp::Profile> profileFor(const WorkingImage &w,
                                                      const QString &profileName)
{
    if (!G::greycard.active() || !w.cam.valid ||
        w.space != ColorSpaceMath::ColorSpace::CameraNative)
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

} // namespace GreycardWb

#endif // GREYCARDWB_H
