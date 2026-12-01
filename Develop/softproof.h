#ifndef SOFTPROOF_H
#define SOFTPROOF_H

#include <QImage>
#include <QString>
#include "Develop/outputtransform.h"

/*
    SOFT PROOFING AND THE GAMUT WARNING (from greycard's trial F1, adopted 2026-11-30;
    Documentation.md 11.44). Develop only.

    Shift+S in Develop (or Develop > Soft Proof) shows the picture as it will look in a
    chosen output, and optionally paints mid grey wherever a color falls outside it. A
    badge in the loupe's bottom left corner names the proof; a click on it turns the
    proof off. Whether the proof is on is NOT remembered (a proof is a look at one
    output, not a state of the window); the target, intent and warning are.

    TWO KINDS OF TARGET, two chains:

      sRGB / Display P3 / Adobe RGB / Rec.2020   (matrix spaces)
          The loupe RENDERS INTO the target (OutputTransform::Space), through Winnow's
          own output step -- the bleed, the display clip or the Oklab gamut op --
          exactly as an export to that space would, then converts it to the display.
          So the proof IS the export, not lcms's idea of it. The gamut warning is
          painted by the output stage (OutputTransform::ToImage, gamutAlarm), the last
          place that still knows the color before it is pulled into the space.
          The intent does not apply: Winnow's output step is the rendering.

      Printer profile (an ICC file)
          The loupe renders into Rec.2020 (every color the develop holds, as Lightroom
          proofs from its working space), then Little CMS's proofing transform takes it
          to the printer's profile under the chosen intent (perceptual, or relative
          colorimetric with black point compensation) and on to the display, emulating
          the printer (cmsFLAGS_SOFTPROOFING). The warning is lcms's GAMUTCHECK with
          the alarm set to the same mid grey. No paper simulation: the step to the
          display is relative, so paper white shows as white.

          The proof runs INSIDE the output step, row by row (OutputTransform::Proof::
          rows): each row is encoded at 16 bits and proofed 16-bit in, 8-bit out, so
          the frame comes back already for the display. The FALLBACK, when that row
          transform cannot be built, converts the 8-bit Rec.2020 frame at the display
          boundary (ToDisplay), whose stretched levels move the small channel of a
          saturated color near the gamut edge by up to ~9 output levels (it can band a
          smooth saturated gradient). The trial let the user pick between the two;
          rows won (2026-11-30).

    WHILE PROOFING, a loupe frame is not the picture's ordinary rendering: it is in the
    proof's space and may carry the warning's grey. MW marks it NOT faithful, so it never
    becomes a devPreview, a thumbnail or the frame Browse is seeded with. The scopes and
    the clipping overlay bin it as it is -- the values the proofed file will hold, which
    is the right question for them (greycard does the same).
*/
namespace SoftProof
{
    /* Stored in QSettings (Develop/softProofTarget): append only. */
    enum class Target { sRGB = 0, DisplayP3 = 1, AdobeRGB = 2, Rec2020 = 3, Printer = 4 };
    /* Develop/softProofIntent. Printer profiles only. */
    enum class Intent { Perceptual = 0, Relative = 1 };

    struct Spec
    {
        bool on = false;                // session only
        Target target = Target::sRGB;
        Intent intent = Intent::Perceptual;
        bool gamutWarning = false;      // off by default, as Lightroom's is
        QString printerProfile;         // ICC path, Target::Printer
        /* The 16-bit row proof for a printer (above). Always true in the app; false
           only in the tests, to reach the display-boundary fallback. */
        bool preciseRows = true;

        /* A printer target with no profile proofs nothing: treated as off. */
        bool active() const
        {
            return on && (target != Target::Printer || !printerProfile.isEmpty());
        }
        bool usesPrinter() const { return active() && target == Target::Printer; }
        /* The space the loupe renders into: the target itself, or Rec.2020 for a
           printer; sRGB when the proof is off. */
        OutputTransform::Space renderSpace() const;
        /* The output stage paints the warning (matrix targets only). */
        bool renderAlarm() const
        {
            return active() && gamutWarning && target != Target::Printer;
        }
        /* "sRGB", "Display P3", ..., or the printer profile's file stem. */
        QString name() const;
        /* The loupe badge: "Proof: sRGB", plus " · gamut" while the warning paints. */
        QString badge() const;

        bool operator==(const Spec &o) const
        {
            return on == o.on && target == o.target && intent == o.intent
                   && gamutWarning == o.gamutWarning && printerProfile == o.printerProfile
                   && preciseRows == o.preciseRows;
        }
        bool operator!=(const Spec &o) const { return !(*this == o); }
    };

    QString TargetName(Target t);
    Target TargetFromInt(int v);

    /* Can this file be proofed against? False with a reason for one lcms cannot open,
       or an abstract / device link / named color profile. */
    bool UsableProfile(const QString &path, QString *why = nullptr);

    /*
        The frame (Format_RGB888 or any 8-bit RGB layout ToDisplay handles, in
        spec.renderSpace()) converted for the screen: through the printer's profile when
        there is one, and to the display's profile (sRGB when none is known). Off, or an
        sRGB proof: DisplayColor::ToDisplay, the ordinary path. Thread-safe; the lcms
        transforms are built once per (spec, display, pixel layout) and kept.
    */
    QImage ToDisplay(const QImage &frame, const Spec &spec);

    /*
        The output step's part of a render under spec (OutputTransform::Proof): the gamut
        warning for a matrix target, and for a printer with preciseRows the 16-bit row
        proof to the display. Empty when the proof is off. Builds (once, then cached)
        the lcms transform, so call it where the render is dispatched, not per row. A
        row transform that cannot be built leaves rows null: the display-boundary path
        then runs instead.
    */
    OutputTransform::Proof OutputStep(const Spec &spec);

    /* The frame of a render made with step, for the screen: already done when the rows
       ran (the frame IS for the display), else ToDisplay. */
    QImage ToDisplay(const QImage &frame, const Spec &spec,
                     const OutputTransform::Proof &step);

    /* The same chain without a display: the frame as the proof's emulation in sRGB
       (relative to an sRGB "monitor"). For the tests. */
    QImage ToSrgbForTest(const QImage &frame, const Spec &spec);
    OutputTransform::Proof OutputStepToSrgbForTest(const Spec &spec);
}

#endif // SOFTPROOF_H
