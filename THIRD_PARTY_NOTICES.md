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
- **MoGe-2 ViT-S, normals** (Lighting mask). Copyright (c) Microsoft Corporation.
  [microsoft/MoGe](https://github.com/microsoft/MoGe), weights
  [microsoft/moge-2-vits-normal](https://huggingface.co/microsoft/moge-2-vits-normal).
  The weights are CC BY-NC-SA 4.0, **non-commercial**:
  [CC-BY-NC-SA-4.0](licenses/CC-BY-NC-SA-4.0.txt). Winnow changed them: converted to ONNX
  by `tools/export_surface_normals.py`, in half precision, without the points and scale
  heads, and with the normals' z axis turned round. The converted file is offered under
  the same license. The code is MIT, and its DINOv2 modules Apache-2.0:
  [moge](licenses/moge.txt), [Apache-2.0](licenses/Apache-2.0.txt).
  This model was made using the Waymo Open Dataset, provided by Waymo LLC under the Waymo
  Dataset License Agreement for Non-Commercial Use, available at
  <https://waymo.com/open/terms>, and your access and use of such work are governed by the
  terms and conditions therein.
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
- **ViTMatte-S, Composition-1k weights** (Refine Edge).
  [hustvl/ViTMatte](https://github.com/hustvl/ViTMatte), Xenova's ONNX export, from its
  pinned Hugging Face commit. Code MIT: [vitmatte](licenses/vitmatte.txt); the model card
  gives the weights as Apache-2.0: [Apache-2.0](licenses/Apache-2.0.txt). They were
  trained on Adobe's Deep Image Matting dataset (Xu, Price, Cohen and Huang, *Deep Image
  Matting*, CVPR 2017), which is licensed for non-commercial use only, so Winnow treats
  the weights as **non-commercial** too.

The SegFormer weights may be used **for non-commercial research or evaluation purposes
only**, under the NVIDIA Source Code License for SegFormer. That restriction applies to
the model file, not to Winnow. The same goes for the MoGe-2 weights under CC BY-NC-SA 4.0.
