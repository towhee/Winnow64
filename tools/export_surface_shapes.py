#!/usr/bin/env python3
"""
Export the shapes half of MoGe-2 ViT-S to ONNX for the Develop Lighting mask
(Utilities/normalpredictor), and verify parity with PyTorch.

    input   "pixels"  float32 [1, 3, H, W]  RGB 0..1, any H and W (long edge ~1024)
    output  "normal"  float32 [1, H, W, 3]  unit; x right, y down, z TOWARD THE CAMERA
    output  "mask"    float32 [1, H, W]     0..1, how sure there is a surface
    output  "points"  float32 [1, H, W, 3]  its place: x right, y down, z INTO the scene,
                                            up to one scale and one shift of z

Choices:
  THE NORMALS' Z IS TURNED ROUND inside the graph (MoGe's points into the scene), so the
      C++ caller cannot get it wrong. The points are left as they are: there z is a
      distance. The ImageNet normalization is in MoGe's own encoder.
  1800 TOKENS. 3600 takes twice as long (1.85 s against 0.87 s, M1 Ultra CPU), differs by
      5 degrees and looked no better.
  THE POINTS give cast shadows and Reach their distances (Develop/lightshadow.h), for 6 MB
      and ~0.2 s. The missing shift is solved there: MoGe's solver is not in the graph.
  THE SCALE HEAD IS DROPPED: nothing needs meters.
  HALF-PRECISION WEIGHTS, FULL-PRECISION MATH. Weights are stored fp16 and Cast to fp32,
      which ONNX Runtime folds away at load: 70 MB instead of 139, 0.02 degrees from
      PyTorch, and no fp16 kernels needed on any platform. onnxconverter-common's fp16
      graph does not load, and simplifying first bakes in 57 MB of position maps.

THE WEIGHTS ARE NON-COMMERCIAL (CC BY-NC-SA 4.0): see THIRD_PARTY_NOTICES.md. Copies of
them labelled MIT are out of date.

Needs: pip install torch torchvision numpy scipy tqdm huggingface_hub onnx onnxruntime
       git clone https://github.com/microsoft/MoGe        (tested at 7ff472d)
       model.pt from huggingface.co/microsoft/moge-2-vits-normal @3e105a1 (checked below)

Writes ReleaseExtras/surface_shapes.onnx (picked up by tools/gen_model_catalog.sh).
Usage: export_surface_shapes.py <MoGe folder> <model.pt>
"""
import hashlib
import os
import sys
import tempfile
import time
import types
import warnings

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "ReleaseExtras", "surface_shapes.onnx")
WEIGHTS_SHA256 = "79a16621928c2bf0ed04659218c55c01075e950507f40bb3332fb4c873d3e1dc"
TOKENS = 1800


def half_weights(graph):
    from onnx import TensorProto, helper, numpy_helper
    kept, casts = [], []
    for w in graph.initializer:
        if w.data_type == TensorProto.FLOAT and np.prod(w.dims) >= 256:
            half = numpy_helper.to_array(w).astype(np.float16)
            kept.append(numpy_helper.from_array(half, w.name + "_f16"))
            casts.append(helper.make_node("Cast", [w.name + "_f16"], [w.name],
                                          to=TensorProto.FLOAT))
        else:
            kept.append(w)
    nodes = casts + list(graph.node)
    del graph.initializer[:], graph.node[:]
    graph.initializer.extend(kept)
    graph.node.extend(nodes)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    source, weights = sys.argv[1:]
    with open(weights, "rb") as f:
        if hashlib.sha256(f.read()).hexdigest() != WEIGHTS_SHA256:
            sys.exit("model.pt is not the version this script was written for")

    os.environ["XFORMERS_DISABLED"] = "1"
    warnings.simplefilter("ignore")
    # Only MoGe's infer() uses utils3d, and infer() is not exported.
    sys.modules.setdefault("utils3d_moge", types.ModuleType("utils3d_moge"))
    sys.path.insert(0, source)
    import onnx
    import onnxruntime as ort
    import torch
    from moge.model.v2 import MoGeModel

    model = MoGeModel.from_pretrained(weights).eval()
    model.onnx_compatible_mode = True
    model.__dict__.get("_modules").pop("scale_head", None)

    class Shapes(torch.nn.Module):
        def __init__(self):
            super().__init__()
            self.model = model

        def forward(self, pixels):
            r = self.model(pixels, torch.tensor(TOKENS))
            return (r["normal"] * torch.tensor([1.0, 1.0, -1.0]), r["mask"],
                    r["points"])

    net = Shapes().eval()
    with tempfile.TemporaryDirectory() as tmp:
        raw = os.path.join(tmp, "raw.onnx")
        with torch.no_grad():
            torch.onnx.export(net, (torch.rand(1, 3, 688, 1024),), raw,
                              input_names=["pixels"],
                              output_names=["normal", "mask", "points"],
                              opset_version=17, dynamo=False,
                              dynamic_axes={"pixels": {2: "h", 3: "w"},
                                            "normal": {1: "h", 2: "w"},
                                            "mask": {1: "h", 2: "w"},
                                            "points": {1: "h", 2: "w"}})
        m = onnx.load(raw)
    half_weights(m.graph)
    onnx.checker.check_model(m)
    onnx.save(m, OUT)
    print(f"wrote {os.path.abspath(OUT)}  {os.path.getsize(OUT) / 1e6:.0f} MB")

    session = ort.InferenceSession(OUT, providers=["CPUExecutionProvider"])
    rng = np.random.default_rng(1)
    worst = 0.0
    for w, h in ((1024, 683), (683, 1024), (1024, 1024), (1024, 300)):
        small = torch.from_numpy(rng.random((1, 3, 12, 12), dtype=np.float32))
        x = torch.nn.functional.interpolate(small, (h, w), mode="bicubic").clamp(0, 1)
        t = time.time()
        a, s, p = session.run(None, {"pixels": x.numpy()})
        took = time.time() - t
        with torch.no_grad():
            b, q, d = net(x)
        deg = np.degrees(np.arccos(np.clip((a * b.numpy()).sum(-1), -1, 1))).mean()
        off = (np.abs(p - d.numpy()).max(-1) / d.numpy()[..., 2]).max()
        worst = max(worst, deg, off * 20)       # 1% of a distance counts as 0.2 degrees
        print(f"  {w}x{h}: {deg:.3f} degrees from PyTorch, surface "
              f"{np.abs(s - q.numpy()).max():.4f}, distances {off:.5f}, {took:.2f} s")
    if worst > 0.2:
        sys.exit("PARITY FAILED")


if __name__ == "__main__":
    main()
