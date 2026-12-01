#ifndef RAWRENDER_H
#define RAWRENDER_H

#include <QString>

struct EditParams;

/*
    WHICH DECODER RENDERS AN IMAGE'S RAW FILE -- per image since 2026-10-14.

    "Render using" (the Raw panel) used to be one global switch, so choosing Apple Raw 9
    on a version changed its master and every other raw too. Now the choice lives in the
    image's recipe (EditParams::rawEngine / appleRawVersion, Global scope), and an image
    that never chose follows the app-wide DEFAULT (G::decodeRawEngine and
    AppleRawDecode::VersionPin, set in Preferences).

    Every site that used to read G::decodeRawEngine asks here instead, with the recipe
    it is rendering:
      o the decode (RawFormat::Decode) -- which engine, which Apple version;
      o WorkingImageCache -- the pre-develop base is per renderer (tag()), so a master
        and its version decoded differently do not hand each other their pixels;
      o the render keys (Metadata::devPreviewKey) -- engineKey() and appleKeyPart()
        reproduce, for an image with no choice of its own, exactly the strings the
        global setting produced, so no existing preview is re-keyed;
      o the Winnow-only features (PMRID "Denoise raw", camera profiles).

    Off macOS Apple is never chosen: a recipe naming it renders with Winnow.
*/
namespace RawRender {

struct Choice
{
    bool apple = false;
    int  applePin = 0;          // with apple: 0 = newest the file supports, N = Apple Raw N

    bool operator==(const Choice &o) const {
        return apple == o.apple && (!apple || applePin == o.applePin);
    }
    bool operator!=(const Choice &o) const { return !(*this == o); }

    /* WorkingImageCache's tag: "w", or "a" + the pin ("a0" = newest), then for Winnow the
       decode quality NOW (qualityKey: "w" Faster, "w|better" Better). */
    QString tag() const;
    /* The same with a quality key captured earlier: RawFormat::Decode reads the quality
       once at its start and files everything it makes under that answer. */
    QString tagWith(const QString &qualityKey) const {
        return apple ? "a" + QString::number(applePin) : "w" + qualityKey;
    }
    /* For the panel's history row and diagnostics: "Winnow", "Apple Raw (newest)",
       "Apple Raw 9". */
    QString label() const;
};

/*
    THE DECODE QUALITY -- how the Winnow engine decodes, the Raw panel's "Decode:" radios
    (notes/Documentation.md 11.17.6, "Faster and Better"). APP-WIDE, like the default
    engine, not a recipe key: it changes how a raw becomes pixels, not the edit.

        Faster  AHD demosaic; "Denoise raw" by PMRID, then AHD (Bayer only).
        Better  Dual AMaZE demosaic (AMaZE where there is detail, VNG4 where flat, the
                threshold from the frame's noise); "Denoise raw" by the learned network,
                which denoises and demosaics in one pass, Bayer and X-Trans
                (ImageFormats/Raw/learneddenoise.h). X-Trans demosaics with Markesteijn.

    The Apple engine ignores it. Read on any thread (atomic); set on the GUI thread by
    MW::setDecodeQuality, persisted as Develop/rawDecodeQuality. The highlight rebuild
    (opposed inpaint + learned fill) is the same under both.
*/
enum class Quality { Faster = 0, Better = 1 };
Quality quality();
void setQuality(Quality q);
/* What each base made under q is filed under, on top of its renderer: the clean base
   (WorkingImageCache, through Choice::tag), the full-strength denoised one (PmridCache's
   variant, MW's keys) and the render keys (Metadata). "" for Faster, so a Faster key is
   what it was before Better existed. */
inline QString qualityKey(Quality q) { return q == Quality::Better ? "|better" : QString(); }

/* The app-wide default: what an image with no choice of its own renders with. */
Choice defaultChoice();
/* The recipe's Global-scope params -> the renderer, falling back to the default. */
Choice resolve(const EditParams &global);
/* A stored recipe (Metadata::readDevelopSidecar's base64 EditStack) -> the renderer.
   Cheap for the common case: a recipe that never chose is not parsed. */
Choice fromBlob(const QString &blob);
/* Write c into params as an EXPLICIT choice. */
void apply(EditParams &global, const Choice &c);

/* Render-key parts. engineKey is the integer the keys have always carried (the
   G::DecodeRawEngine value); appleKeyPart is "" for Winnow, else the Apple version and
   SupportFingerprint (see Metadata.cpp "THE APPLE DECODER VERSION"). */
int engineKey(const Choice &c);
QString appleKeyPart(const Choice &c);

} // namespace RawRender

#endif // RAWRENDER_H
