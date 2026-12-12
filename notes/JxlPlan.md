# Standalone JPEG XL (.jxl) Support — Plan

Status: planned 2026-12-10; BUILT 2026-12-12 (tst_jxl passes; untested in-app, no Win/Linux check). See Documentation.md 3.6.3.2 for what was built and where it departs from this plan.

## Context
Winnow decodes JPEG XL only inside DNG 1.7 files (`ImageFormats/Dng/dngjxl.cpp`, libjxl
behind `WINNOW_HAVE_JXL`, linked on all three platforms). Standalone `.jxl` files are
not in `Metadata::supportedFormats`, so they are not listed. Qt 6.11 has no JXL image
plugin on Mac or Windows (Linux kimageformats has one), so Winnow decodes with libjxl
itself on every platform.

## 1. Decoder — `ImageFormats/Jxl/jxl.{h,cpp}` (~250 lines)
- Decode the whole file to QImage: 8-bit for browse, `Format_RGBA64` for high-bit files
  so Develop keeps the depth. Reuse the pattern in `DngJxl::Decode`.
- Orientation: `JxlDecoderSetKeepOrientation(true)` and report the codestream
  orientation as `m.orientation`, so jxl joins `rotateFormats` and user rotation works
  as for JPEG. The codestream orientation overrides Exif (per spec).
- Color: `JxlDecoderGetColorAsICCProfile` into `m.iccBuf`; jxl joins `iccFormats`.
- Threads: a custom `JxlParallelRunner` on Winnow's parallelFor, rather than shipping
  `jxl_threads` on every platform.

## 2. Thumbnails — new `Thumb::loadFromJxl`
JPEG XL can carry a thumbnail, but not a JPEG one:
- The codestream header has an optional **preview frame** (`JxlBasicInfo::have_preview`,
  `JxlPreviewHeader`), a small JXL-coded frame near the start. libjxl decodes it alone
  via `JXL_DEC_PREVIEW_IMAGE` + `JxlDecoderSetPreviewOutBuffer`.
- libjxl's encoder API (`encode.h`) has no preview call, so cjxl and libjxl-based apps
  normally write none. How common previews are in real files is unmeasured.
- The `Exif` box is a TIFF structure and can hold an IFD1 JPEG thumbnail.
- Lossy (VarDCT) files decode cheaply at 1:8 (progressive DC).

Order, stopping at the first that gives a thumb >= the thumbnail size:
1. Preview frame, if `have_preview` (subscribe `JXL_DEC_BASIC_INFO |
   JXL_DEC_PREVIEW_IMAGE`; stop after the preview event).
2. Exif IFD1 JPEG, if parseJXL found one (`m.offsetThumb/lengthThumb`, file-absolute
   via the box offset) → existing `loadFromJpgData`, checked against the codestream
   size/orientation (StaleThumb rule).
3. DC 1:8 decode: `JxlDecoderSetProgressiveDetail(kDC)` + `JxlDecoderFlushImage`.
4. Full decode + scale (lossless/modular files).

A preview/DC thumb is not the full size: report an invalid full QSize as the HEIC path
does (`setImageDimensions(fPath, QSize(), ...)`).

## 3. Metadata — `Metadata::parseJXL` (~200 lines)
- `FileFamily::JXL` in `sniffFamily` / `extensionFamily` / `reconcileExt`: bare
  codestream `FF 0A`, or the 12-byte container signature.
- Box walk: `Exif` (skip the 4-byte offset) → existing IFD/Exif parse; `xml ` → XMP;
  `brob` (brotli-wrapped Exif/XMP) via libjxl `JxlDecoderSetDecompressBoxes`. A `brob`
  that cannot be unpacked is an issue logged for the file, not skipped silently.
- Dimensions and bit depth from `JxlBasicInfo` (header only, cheap).

## 4. Wiring (~100 lines, ~8 files)
- `Metadata::initSupportedFiles`: add jxl to `supportedFormats`, `hasMetadataFormats`,
  `rotateFormats`, `iccFormats`, `sidecarFormats` — only when `DngJxl::Available()`, so
  a build without libjxl never lists files it cannot show. Ratings/labels go to the XMP
  sidecar; writing XMP into the JXL is out of scope.
- Decode branches: `ImageDecoder::load` (Develop goes through `decodeIndependent`),
  `Thumb::loadThumb`, `Pixmap::loadIndependent` (Find Duplicates),
  `Image/slidepreview.cpp`.

## 5. Docs and tests
- Documentation.md section; help docs supported-format list.
- `tst_jxlboxes`, byte-built like `tst_heicboxes` (Exif with IFD1 thumb, brob).
- Decode test with cjxl fixtures: lossy, lossless, 16-bit, rotated, Exif/XMP plain and
  brob; plus one fixture WITH a preview frame (needs a non-libjxl writer or a
  hand-built file — to find).
- Timing probe on a real folder: per-path counts + ms (preview / Exif / DC / full) so
  the thumbnail order is confirmed by measurement.
- ctest; Ubuntu and Windows VM checks.

## Out of scope / later
- Export to JXL (the encoder is in the same libjxl).
- HDR (PQ/HLG) tone mapping for display — decodes, but not tone-mapped.
- Animated JXL — first frame only.
- Reconstructing the original JPEG from a losslessly recompressed JXL.

## Risks
- Decode speed vs libjpeg-turbo — instrument before tuning.
- The static Mac release libjxl must include box decompression (`brob`); check in the
  release build.

Estimate: ~600–800 lines. Phases 1 + 4 alone give browsing and the loupe.
