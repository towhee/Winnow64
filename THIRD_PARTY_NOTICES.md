# Third-Party Notices

Winnow is Copyright (C) Rory Hill and is licensed under the **GNU General Public
License, version 3 only** (GPL-3.0-only). The full text is in [LICENSE](LICENSE).

Winnow uses and redistributes the open-source software listed below. Each component
remains under its own license. The full license texts are in the [licenses](licenses)
folder. Winnow also shows this page and those texts from **Help > About Winnow >
Third-party licenses**.

Where a library is licensed under the GNU LGPL, Winnow links it dynamically, so you may
replace it with a modified version. The source code of each LGPL library is available
from the upstream project linked below, or on request from the Winnow author.

## Application framework

- **[Qt 6](https://www.qt.io/)** (Core, Gui, Widgets, Multimedia, Network, Sql, Svg,
  Concurrent). Application framework.
  LGPL-3.0: [LGPL-3.0](licenses/LGPL-3.0.txt).
  Qt contains further third-party code, listed in
  [Licenses Used in Qt](https://doc.qt.io/qt-6/licenses-used-in-qt.html).
- **[FFmpeg](https://ffmpeg.org/)**, bundled with Qt Multimedia. Video playback.
  LGPL-2.1-or-later: [LGPL-2.1](licenses/LGPL-2.1.txt).

## Image processing and file formats

- **[OpenCV](https://opencv.org/)**. Image processing and neural network inference.
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt), [copyright](licenses/opencv.txt).
- **[libjpeg-turbo](https://libjpeg-turbo.org/)**. JPEG decoding.
  IJG, BSD-3-Clause and Zlib: [libjpeg-turbo](licenses/libjpeg-turbo.md).
  This software is based in part on the work of the Independent JPEG Group.
- **[LibTIFF](https://libtiff.gitlab.io/libtiff/)**. TIFF decoding.
  libtiff license (BSD-like): [libtiff](licenses/libtiff.md).
- **[zlib](https://zlib.net/)**. Compression.
  Zlib: [zlib](licenses/zlib.txt).
- **[Little CMS 2](https://www.littlecms.com/)**, source included in `Lcms2/`. Color
  management. MIT: [lcms2](licenses/lcms2.txt).
- **[libheif](https://github.com/strukturag/libheif)** (Windows). HEIF/HEIC decoding.
  LGPL-3.0-or-later: [LGPL-3.0](licenses/LGPL-3.0.txt).
- **[libde265](https://github.com/strukturag/libde265)** (Windows). HEVC decoding for
  HEIF. LGPL-3.0-or-later: [LGPL-3.0](licenses/LGPL-3.0.txt).
- **[libjxl](https://github.com/libjxl/libjxl)**. JPEG XL decoding (DNG 1.7).
  BSD-3-Clause: [libjxl](licenses/libjxl.txt). It includes or links
  **[Brotli](https://github.com/google/brotli)** (MIT: [brotli](licenses/brotli.txt)),
  **[Highway](https://github.com/google/highway)**
  (Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt)) and, on Windows,
  **[skcms](https://skia.googlesource.com/skcms/)** (BSD-3-Clause: [skcms](licenses/skcms.txt)).
- **[LibRaw](https://www.libraw.org/)**. The Fujifilm compressed RAF and Canon CR3
  decoders are ported from LibRaw into `ImageFormats/Fuji/fujicompressed.cpp` and
  `ImageFormats/Canon/crxcodec.cpp`. LGPL-2.1 or CDDL-1.0, used under LGPL-2.1:
  [LibRaw](licenses/libraw.txt), [LGPL-2.1](licenses/LGPL-2.1.txt).
- **[ONNX Runtime](https://onnxruntime.ai/)**. Neural network inference.
  MIT: [onnxruntime](licenses/onnxruntime.txt).
- **[ExifTool](https://exiftool.org/)** by Phil Harvey. Metadata writing.
  Same terms as Perl (Artistic-1.0-Perl or GPL-1.0-or-later):
  [ExifTool](licenses/exiftool.txt), [Artistic](licenses/Artistic-1.0-Perl.txt).

## Libraries bundled as dependencies (macOS)

OpenCV and ONNX Runtime pull these in, and they ship inside the macOS application.

- **[Abseil](https://abseil.io/)**. Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).
- **[Protocol Buffers](https://protobuf.dev/)**, including utf8_range.
  BSD-3-Clause: [protobuf](licenses/protobuf.txt).
- **[oneTBB](https://github.com/uxlfoundation/oneTBB)**.
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).
- **[OpenVINO](https://github.com/openvinotoolkit/openvino)**.
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).
- **[OpenBLAS](https://www.openblas.net/)**.
  BSD-3-Clause: [openblas](licenses/openblas.txt).
- **[LLVM OpenMP runtime](https://openmp.llvm.org/)** (libomp).
  Apache-2.0 WITH LLVM-exception: [libomp](licenses/libomp.txt).
- **GCC runtime libraries** (libgfortran, libquadmath, libgcc_s).
  GPL-3.0 WITH GCC-exception-3.1:
  [GCC Runtime Library Exception](licenses/GCC-Runtime-Exception-3.1.txt).
- **[OpenEXR](https://openexr.com/)**. BSD-3-Clause: [openexr](licenses/openexr.md).
- **[Imath](https://github.com/AcademySoftwareFoundation/Imath)**.
  BSD-3-Clause: [imath](licenses/imath.md).
- **[OpenJPEG](https://www.openjpeg.org/)**.
  BSD-2-Clause: [openjpeg](licenses/openjpeg.txt).
- **[OpenJPH](https://github.com/aous72/OpenJPH)**.
  BSD-2-Clause: [openjph](licenses/openjph.txt).
- **[libpng](http://www.libpng.org/pub/png/libpng.html)**.
  libpng-2.0: [libpng](licenses/libpng.txt).
- **[libwebp](https://chromium.googlesource.com/webm/libwebp)**, including sharpyuv.
  BSD-3-Clause: [webp](licenses/webp.txt).
- **[libdeflate](https://github.com/ebiggers/libdeflate)**.
  MIT: [libdeflate](licenses/libdeflate.txt).
- **[XZ Utils](https://tukaani.org/xz/)** (liblzma). 0BSD: [xz](licenses/xz.txt).
- **[Zstandard](https://facebook.github.io/zstd/)**.
  BSD-3-Clause: [zstd](licenses/zstd.txt).
- **[pugixml](https://pugixml.org/)**. MIT: [pugixml](licenses/pugixml.md).

## Adapted source code

- **[LightCraft](https://github.com/storytold/lightcraft)**. Ported from LightCraft:
  the PPG, AHD and X-Trans raw demosaic algorithms in `ImageFormats/Raw/demosaic.cpp`
  (`crates/raw/src/demosaic`), the hot-pixel suppression in `ImageFormats/Raw/hotpixel.cpp`
  (`crates/raw/src/hotpixel.rs`), the highlight reconstruction in
  `ImageFormats/Raw/highlightrecon.cpp` (`crates/raw/src/highlight.rs`) and the
  focus stacker's local alignment in `FocusStack/fslocalalign.cpp`
  (`crates/merge/src/flow.rs`, `refine.rs`). Copyright (c) 2026 ArtCraft Team and the
  LightCraft contributors. MIT: [lightcraft](licenses/lightcraft.txt).

- **[greycard](https://github.com/jessolmstead/greycard)**. Ported from greycard
  (@6986f89): the Oklab gamut op in `Develop/gamutop.cpp`
  (`crates/greycard-render/src/gamut.rs`, itself written from Björn Ottosson's gamut
  clipping and ACES 1.3 Reference Gamut Compression) and the grey-edge auto white
  balance in `Develop/whitebalance.cpp` (`crates/greycard-core/src/color.rs`,
  `auto_neutral`, after van de Weijer, Gevers and Gijsenij 2007). Copyright Jess
  Olmstead. GPL-3.0-or-later, used here under GPL-3.0: [GPL-3.0](LICENSE). Camera
  Match (`Develop/CameraMatch/`) follows greycard-match's method (`docs/camera-match.md`:
  fitting the camera's own JPEGs, its regularization and monochrome test), written
  anew as a DNG profile fit.
  The raw decode stages below were trials and are adopted (2026-11-30). The opposed
  highlight inpaint in `ImageFormats/Raw/highlightopposed.cpp`
  (`crates/greycard-core/src/develop/highlights.rs`), which greycard ported from
  [darktable](https://www.darktable.org) (`src/iop/hlreconstruct/opposed.c` and
  `segbased.c`; copyright the darktable developers; the algorithm by Hanno Schwalm
  with garagecoder and Iain of the G'MIC team). GPL-3.0-or-later, used here under
  GPL-3.0: [GPL-3.0](LICENSE). Its post-demosaic fade is from LightCraft's
  `highlight.rs` (MIT, above).
  Also the learned highlight fill in `ImageFormats/Raw/highlightfill.cpp`
  (`crates/greycard-core/src/develop/highlight_fill/` and its reference
  `scripts/highlight-fill-oracle/`). Its trained weights are compiled in from
  `ImageFormats/Raw/HighlightFill/hl-1.bin` (`crates/greycard-ai/src/highlight/hl-1.bin`;
  trained by the author on the author's own photographs). The oracle fixtures are in
  `tests/fixtures/highlightfill`. Copyright Jess Olmstead. GPL-3.0-or-later, used here
  under GPL-3.0: [GPL-3.0](LICENSE).
  Also the learned raw denoise of the Better decode in
  `ImageFormats/Raw/learneddenoise.cpp`: the tiling and
  its checks (`crates/greycard-ai/src/denoise.rs`), the variance-stabilizing transform
  (`crates/greycard-core/src/develop/denoise.rs`, `Vst`, after Makitalo and Foi) and the
  frame noise estimate (`crates/greycard-core/src/develop/noise.rs`). Copyright Jess
  Olmstead. GPL-3.0-or-later, used here under GPL-3.0: [GPL-3.0](LICENSE). Its Bayer
  network is greycard's own, trained by the author (`tools/denoise`) and downloaded on
  demand, not shipped: `learned_denoise.onnx` is byte for byte `denoise-v15.onnx` from
  [huggingface.co/jessolmstead/greycard-denoise](https://huggingface.co/jessolmstead/greycard-denoise)
  @39bced6. GPL-3.0: [GPL-3.0](LICENSE). Its Fujifilm X-Trans half, from greycard
  @b79fa10a: the X-Trans tiling and phase-keeping mirror (`denoise.rs`, `run_xtrans`,
  `XMirror`), the X-Trans noise residual (`noise.rs`) with the plane-exact weights of
  `crates/greycard-core/src/develop/sites.rs`, and its X-Trans network, downloaded on
  demand: `learned_denoise_xtrans.onnx` is byte for byte `xtrans-balanced.onnx` from the
  same repository @39bced6. Copyright Jess
  Olmstead. GPL-3.0-or-later (networks GPL-3.0), used here under GPL-3.0:
  [GPL-3.0](LICENSE).
  Also the model masks (`Develop/modelmask.h`) and Inpaint's Fast and Best engines
  (adopted 2026-11-30; greycard's trials M1-M5): the BiRefNet, EoMT, SAM 2.1 and SAM 3
  pre- and post-processing in
  `Utilities/inference/birefnet.cpp`, `eomtscene.cpp`, `sam21predictor.cpp` and
  `sam3people.cpp` (`crates/greycard-ai/src/subject.rs`, `sky.rs`, `landscape.rs`,
  `sam.rs`, `sam3.rs`), from greycard @59c2826. Copyright Jess Olmstead. GPL-3.0-or-later, used here under GPL-3.0:
  [GPL-3.0](LICENSE).
  Also the HDR merge (Tools > Image Merge > HDR, 2026-12-17), from greycard @0a02ea7:
  the merge arithmetic in `ImageMerge/hdrmerge.cpp` (`crates/greycard-core/src/merge/mod.rs`:
  the measured exposure, the clip mask, the inverse-variance accumulator and its
  all-clipped fill, the pair noise fit, the headroom and the NoiseProfile fit), the
  movement test in `ImageMerge/mergealign.cpp` and the merge's order in
  `ImageMerge/hdrmergejob.cpp` (`crates/greycard-engine/src/merge/mod.rs`, `check_moved`
  and `hdr_of`). Copyright Jess Olmstead. GPL-3.0-or-later, used here under GPL-3.0:
  [GPL-3.0](LICENSE).
  Also the float-mosaic demosaics (Better uses Dual AMaZE; adopted 2026-11-30), from greycard's Rust ports @6986f89
  (`crates/greycard-core/src/develop/rcd.rs`, `amaze.rs`, `vng4.rs`, `dual.rs`): RCD in
  `ImageFormats/Raw/demosaicrcd.cpp`, AMaZE in `ImageFormats/Raw/demosaicamaze.cpp`, and
  VNG4 and the dual demosaic in `ImageFormats/Raw/demosaicdual.cpp`; and, from greycard
  @b79fa10a (`xtrans.rs`, with the golden values of `xtrans_golden.rs` in
  `tests/unit/tst_demosaic.cpp`), Markesteijn's X-Trans demosaic in
  `ImageFormats/Raw/demosaicmarkesteijn.cpp`. Copyright Jess Olmstead. GPL-3.0-or-later, used
  here under GPL-3.0: [GPL-3.0](LICENSE). Their sources:
  - **[RCD](https://github.com/LuisSR/RCD-Demosaicing)**, Ratio Corrected Demosaicing
    (`rcd_demosaicing.c`, release 2.3). Copyright Luis Sanz Rodríguez.
    GPL-3.0-or-later, used here under GPL-3.0: [GPL-3.0](LICENSE).
  - **[RawTherapee](https://www.rawtherapee.com)** AMaZE (`rtengine/amaze_demosaic_RT.cc`;
    copyright 2008-2010 Emil Martinec, optimized by Ingo Weyrich, with ideas of Luis
    Sanz Rodríguez and Paul Lee), VNG4 (`rtengine/vng4_demosaic_RT.cc`,
    after the VNG interpolation in Dave Coffin's dcraw) and the dual demosaic
    (`rtengine/dual_demosaic_RT.cc`, and the blend mask in `rtengine/rt_algo.cc`).
    Copyright Ingo Weyrich and the RawTherapee developers. GPL-3.0-or-later, used here
    under GPL-3.0: [GPL-3.0](LICENSE).
  - **[RawTherapee](https://www.rawtherapee.com)** Markesteijn X-Trans demosaic
    (`rtengine/xtrans_demosaic.cc`, `xtrans_interpolate` and
    `xtransborder_interpolate`, code dated 2018-04-18): Frank Markesteijn's algorithm,
    first published in Dave Coffin's dcraw (`xtrans_interpolate`, 2012), adapted to
    RawTherapee and optimized by Ingo Weyrich (2014). GPL-3.0-or-later, used here under
    GPL-3.0: [GPL-3.0](LICENSE).

- **[Pillow](https://github.com/python-pillow/Pillow)** bilinear resampling
  (`src/libImaging/Resample.c`, 12.3), ported through greycard into
  `Utilities/inference/sam3people.cpp` (`Sam3People::pillowBilinear`) so SAM 3 sees the
  bytes greycard's trial fed it. Copyright Secret Labs AB, Fredrik Lundh, Jeffrey A. Clark
  and contributors. MIT-CMU; the notice is reproduced in full in that file.

## Data

- **[lensfun](https://lensfun.github.io/) lens database**, data only, compiled in. Lens
  corrections. CC BY-SA 3.0: [CC-BY-SA-3.0](licenses/CC-BY-SA-3.0.txt).
  Lens profiles from the lensfun project (lensfun.github.io), CC BY-SA 3.0.

- **[rawler](https://github.com/dnglab/dnglab/tree/main/rawler) camera definitions**
  (dnglab project), data only, compiled in. The illuminant-A color matrices in
  `ImageFormats/Raw/cameramatrixa.cpp`, generated from `rawler/data/cameras` by
  `tools/gen_cameramatrix_a.py`. Authors Daniel Vogelbacher and Pedro Côrte-Real.
  LGPL-2.1: [LGPL-2.1](licenses/LGPL-2.1.txt).

Winnow does not ship Adobe camera profiles (.dcp). It reads them only where the user
already has them installed.

## Neural network models

Most models are not part of the application. Winnow downloads them from winnow.ca the
first time a feature needs them. They are converted to ONNX from the upstream weights
below and keep their upstream licenses.

- **Focus point model** (Focus point detection). Winnow's own model.
  GPL-3.0-only: [LICENSE](LICENSE).
- **PMRID** (Raw denoise). [MegEngine/PMRID](https://github.com/MegEngine/PMRID).
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).
- **U²-Net** (Select Subject). [xuebinqin/U-2-Net](https://github.com/xuebinqin/U-2-Net).
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).
- **Sky segmentation** (Select Sky).
  <https://github.com/xiongzhu666/Sky-Segmentation-and-Post-processing>.
  MIT: [skyseg](licenses/skyseg.txt).
- **SegFormer-B4, ADE20K** (Select Sky).
  [NVlabs/SegFormer](https://github.com/NVlabs/SegFormer).
  NVIDIA Source Code License, **non-commercial**: [segformer](licenses/segformer.txt).
- **Depth Anything V2 Small** (Depth Range mask, Lens Blur).
  [DepthAnything/Depth-Anything-V2](https://github.com/DepthAnything/Depth-Anything-V2).
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt). Only the Small model is
  Apache-2.0; the larger ones are non-commercial and are not used.
- **MI-GAN** (Spot removal).
  [Picsart-AI-Research/MI-GAN](https://github.com/Picsart-AI-Research/MI-GAN).
  MIT: [migan](licenses/migan.txt).
- **LaMa** (Generative fill). [advimman/lama](https://github.com/advimman/lama).
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).
- **SAM 2**, encoder and decoder (Object mask, Segmenter).
  [facebookresearch/sam2](https://github.com/facebookresearch/sam2).
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).
- **SigLIP 2**, image tower (Audit Keywords).
  [google-research/big_vision](https://github.com/google-research/big_vision).
  Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).

These are downloaded from the pinned Hugging Face commits greycard fetches rather than
from winnow.ca (except SAM 3's image encoder, below):

- **BiRefNet lite** (Subject (BiRefNet) mask).
  [ZhengPeng7/BiRefNet](https://github.com/ZhengPeng7/BiRefNet), the onnx-community
  fp16 export. MIT: [birefnet](licenses/birefnet.txt).
- **EoMT-S, COCO panoptic 640** (Scene (EoMT) mask).
  [tue-mps/eomt](https://github.com/tue-mps/eomt), greycard's export. MIT:
  [eomt](licenses/eomt.txt); its DINOv2 backbone
  [facebookresearch/dinov2](https://github.com/facebookresearch/dinov2), Apache-2.0:
  [Apache-2.0](licenses/Apache-2.0.txt).
- **SAM 2.1 Hiera small** (Object (SAM 2.1) mask).
  [facebookresearch/sam2](https://github.com/facebookresearch/sam2), the onnx-community
  export. Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt).
- **SAM 3**, image encoder and decoder, and greycard's phrase table (People (SAM 3)
  mask). [facebookresearch/sam3](https://github.com/facebookresearch/sam3), greycard's
  fp16 export; Winnow converts the image encoder to fp32 (`tools/export_sam3_fp32.py`)
  and hosts that file on winnow.ca. The SAM License (Meta): [SAM License](licenses/sam.txt).
- **SAM 3 language encoder** (Custom (SAM 3) mask).
  [facebookresearch/sam3](https://github.com/facebookresearch/sam3), the fp16 export by
  [wkentaro/sam3-onnx](https://github.com/wkentaro/sam3-onnx) (export code MIT), from
  its pinned Hugging Face commit. The SAM License (Meta): [SAM License](licenses/sam.txt).
- **CLIP's tokenizer**: its merge list, from the pinned openai/clip-vit-base-patch32
  commit, and `Utilities/inference/cliptokenizer.cpp`, a port of
  [openai/CLIP](https://github.com/openai/CLIP)'s `simple_tokenizer.py`. MIT:
  [clip](licenses/clip.txt).

The SegFormer weights may be used **for non-commercial research or evaluation purposes
only**, under the NVIDIA Source Code License for SegFormer. That restriction applies to
the model file, not to Winnow.
