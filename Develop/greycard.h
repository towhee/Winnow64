#ifndef GREYCARD_H
#define GREYCARD_H

#include <QString>
#include <QStringList>

/*
    GREYCARD TRIALS -- the switches for the changes ported or derived from greycard
    (github.com/jessolmstead/greycard, GPL-3.0-or-later) that are not yet adopted or
    dropped. The plan, the measurements and the order are in notes/GreycardPlan.md;
    Documentation.md 11.6.13 (the machinery) and 11.6.14 (M1-M5) describe them.

    PRE-RELEASE AND G::isRory ONLY. trialsOn() is false for every other user whatever
    the stored settings say, so nothing here can reach a release build. The Preferences
    group that sets these (Preferences::addGreycard) is likewise built only for isRory.

    LEFT (2026-11-30): M1-M5, the model masks and the Remove replace tool. They are
    features, not A/B variants of a shipping render, so there is no hold-to-compare any
    more.

    ADOPTED (2026-11-30), no longer trials: C1 + C2 (Winnow Standard as a dual-illuminant
    profile, CameraProfileStore::winnowStandard), C3 (the Oklab gamut op, Develop/
    gamutop.h), C4 (Camera Match, Develop/CameraMatch), C5 (grey-edge Auto white balance)
    and C6 (learned body baseline, Develop/bodybaseline.h). Then A1 + A3 (the Raw panel's
    Faster / Better decode and Assess, RawRender::Quality, Develop/decodecompare.h) and
    A2 (opposed highlight inpaint + learned fill, the shipping highlight rebuild). Then
    F1 (soft proofing, Develop/softproof.h), F3 + F4 (the clipping overlay and focus
    peaking, MW::updateClipOverlay) and F5 (lens vignetting held at the calibration's
    corner, LensProfile::Frame::vigHoldAtCorner). Then F2 (the waveform and RGB parade
    in the scopes strip, Develop/Scopes/waveformview.h).

    GLOBAL STATE, NOT SIDECAR KEYS. A trial is a comparison, not an edit, so it must not
    be written into a recipe a later build would have to keep honoring. A trial that is
    adopted becomes an ordinary EditParams key (with its migration) at that point.

    Kept out of Main/global.h on purpose: almost every translation unit includes that.
    Only the code a trial touches includes this header.
*/
namespace G {

extern bool isRory;     // Main/global.h; redeclared so this header stands alone

struct Greycard {
    bool enabled = true;                                       // master switch

    /* M5: the Remove (RORem) replace tool's sampler (Utilities/inference/roremfill.h):
       LCM over 4 steps (the LoRA UNet, 3 calls) when false, RORem's own Euler over 25
       (24 calls, about eight times as long) when true. Only Remove spots change. */
    bool removeEuler = false;

    /* The headless tools (Winnow --dumpworking, developrender) are not the Rory build and
       read no settings; they opt in with greycard=1 on their command line, which sets
       this as well as enabled. Never set by the app. */
    bool allowHeadless = false;

    /* Are trials switched on in the app (Preferences)? What the status-bar badge and
       every trial's UI test. */
    bool trialsOn() const { return enabled && isRory; }

    /* trialsOn(), or a headless tool that opted in. */
    bool active() const { return enabled && (isRory || allowHeadless); }

    /* The render-key part: a trial mask (M1-M4) or Remove spot (M5) renders only with
       trials on (blank or skipped with them off), so a preview made either way must
       miss the other way. Empty when inactive, so no shipping key changes. 4 since the
       F5 vignetting trial (":vc1" in 3) was adopted. */
    QString key() const { return active() ? QStringLiteral("|greycard=4") : QString(); }
};

extern Greycard greycard;       // defined in Main/global.cpp

/*
    One command-line argument of a headless tool (developrender, Winnow --cameramatch):

        greycard=1          opt in (sets enabled and allowHeadless); 0 opts out

    No on/off trial is left that a headless tool can render (2026-11-30), so every other
    gc.<name> key is refused as unknown. Returns 1 when it was a greycard argument and
    was applied, 0 when the key is not a greycard one (the caller handles it), -1 when
    the value is bad (err says why).
*/
inline int parseToolArg(Greycard &g, const QString &key, const QString &value,
                        QString &err)
{
    if (key == QLatin1String("greycard")) {
        if (value != QLatin1String("0") && value != QLatin1String("1")) {
            err = QString("greycard=%1: expected 0 or 1").arg(value);
            return -1;
        }
        g.enabled = g.allowHeadless = value == QLatin1String("1");
        return 1;
    }
    if (key.startsWith(QLatin1String("gc."))) {
        err = QString("unknown greycard trial %1").arg(key);
        return -1;
    }
    return 0;
}

} // namespace G

#endif // GREYCARD_H
