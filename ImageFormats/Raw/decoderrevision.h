#ifndef DECODERREVISION_H
#define DECODERREVISION_H

#include <QString>

namespace RawDecoder {

/*
    Per-format revision of the sensor decoder, folded into every devPreview / developed
    thumbnail key (Metadata::renderKey). BUMP A FORMAT'S NUMBER when a decoder fix
    changes its pixels -- black level, white level, as-shot WB, matrix, crop -- so the
    previews and sidecar thumbnails rendered by the old decoder MISS and are rebuilt,
    while every other format keeps its keys and its cache.

    0 means "never bumped" and leaves the key exactly as it was before this table existed,
    so adding a format here costs nothing until it is bumped. Header-only so Metadata (and
    the unit tests that link it) need not pull in rawformat.cpp.

    History:
      cr2 1, cr3 1  2026-10-10  masked-border black level averaged lit columns
                                (7D Mark II black 2130 vs 2047): green cast. See
                                canon.cpp UnpackCfa.
      dng 1         2026-11-09  AnalogBalance folded into the matrix (iPhone ProRAW
                                rendered off-white); the file's own BaselineExposure
                                and ProfileGainTableMap applied. See dng.cpp RenderInfo.
      dng 2         2026-11-09  AsShotNeutral (1, 1, 1) honoured, not read as "none"
                                (ProRAW rendered at D65: yellow indoors). See
                                RawSensorInfo::asShotStated.
      dng 3         2026-11-09  not a decoder change: an unedited ProRAW renders with
                                its profile curve (Auto), whose knee moved to 0.80
                                (CameraCurve::kProfileKneeY). Bumped here, not
                                DevelopRevision::kIdentity, to rebuild only DNGs.
      dng 4         2026-11-09  likewise: ProRAW's embedded curve now per channel
                                (OutputLook::curvePerChannel).
      dng 5         2026-11-09  likewise: GamutClip in place of HighlightRolloff for it.
      raf 1         2026-11-20  not a decoder change: X-Trans demosaic 5x5 window ->
                                XTransDirectional (Demosaic). Bumped here, not
                                kDemosaicRevision, to rebuild only Fuji previews (an
                                X-Trans DNG keeps its old preview until re-edited).
      nef 1         2026-11-27  uncompressed NEF decoded (it fell back to the embedded
                                JPEG, and that small fallback picture was cached under
                                the default-render key); D2X cropped to 4312 columns
                                (8 non-image columns on the right). See nikon.cpp.
      nef 2         2026-12-03  D100 NEFs labelled compressed but packed 12-bit with a
                                pad byte every 15 bytes decoded (they fell back to the
                                570 px embedded preview, cached as their devPreview).
                                See nikon.cpp unpackPaddedPacked12.
*/
inline int revision(const QString &ext)
{
    const QString e = ext.toLower();
    if (e == "cr2" || e == "cr3") return 1;
    if (e == "nef") return 2;
    if (e == "dng") return 5;
    if (e == "raf") return 1;
    return 0;
}

/*
    Revision of the raw DENOISER (PMRID: its noise model, tiling, blend), folded into the
    devPreview / developed-thumbnail key only for renders that run it -- the Winnow
    engine with the denoise wanted (Metadata::denoiserKeyPart). BUMP when a PMRID change
    alters its output, so previews built by the old denoiser miss and are rebuilt while
    Apple-engine and un-denoised previews keep their keys. 0 = never bumped (no key part).

    History:
      1  2026-10-16  blind noise estimate fitted k ~3000x too high on some uncalibrated
                     bodies (LX3 at ISO 80): magenta render. See pmrid.cpp estimateKB.
*/
inline constexpr int kDenoiserRevision = 1;

/*
    Revision of the shared MOSAIC stages the Winnow engine runs for every format --
    hot-pixel suppression (hotpixel.cpp), the demosaic (demosaic.cpp) and highlight
    reconstruction (highlightopposed.cpp + highlightfill.cpp on Bayer, highlightrecon.cpp
    otherwise) -- folded into the devPreview / developed-thumbnail key
    for Winnow-engine renders only (Metadata::demosaicKeyPart): the Apple engine never
    runs it, so its previews keep their keys. BUMP when a demosaic change alters pixels.
    0 = never bumped (no key part).

    History:
      1  2026-11-20  Bilinear -> AHD (Hirakawa & Parks, ported from LightCraft): sharper,
                     no zipper along edges. See demosaic.h.
      2  2026-11-20  hot photosites replaced in the mosaic before the demosaic
                     (ported from LightCraft). See hotpixel.h.
      3  2026-11-20  clipped highlights reconstructed (HighlightRecon, ported from
                     LightCraft) in place of NeutraliseClipped's cap: blown skies keep
                     their color into the clip, white fur no longer pink. See
                     RawColor::ReconstructHighlights.
      4  2026-11-22  a pale pixel with only one channel clipped keeps its measured
                     color instead of fading to neutral from the first clip: faint
                     stains on blown white paint survive, as in Lightroom. See
                     highlightrecon.cpp.
      5  2026-11-30  Bayer highlights rebuilt on the mosaic by darktable's opposed
                     inpaint, then faded to neutral where two channels clipped and filled
                     by greycard's learned highlight fill (hl-1): a blown sun or lamp is
                     a lit disk, not a flat plateau. Adopted from greycard trial A2. The
                     decode quality (Faster / Better) is a key part of its own
                     (Metadata demosaicKeyPart), not a revision.
      6  2026-12-28  AHD (Faster, Bayer) runs on the white-balanced mosaic: thin dark
                     lines on white no longer come out teal. See Demosaic::AhdBayer.
*/
inline constexpr int kDemosaicRevision = 6;

} // namespace RawDecoder

#endif // DECODERREVISION_H
