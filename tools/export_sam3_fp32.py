#!/usr/bin/env python3
"""
SAM 3's image encoder at full precision, for the People (SAM 3) mask (ported from greycard;
Utilities/inference/sam3people.h).

greycard publishes the encoder only as fp16 (jessolmstead/greycard-sam3 @1e8b05a,
sam3_image_encoder_fp16.onnx). On a CPU fp16 is the slow path -- ORT casts round most
nodes -- and Homebrew's ORT 1.29 cannot load it at all (ConstantFolding throws while it
inlines the graph's If nodes). This writes ReleaseExtras/sam3_image_encoder_fp32.onnx:

  1. every fp16 initializer and Constant to fp32, every Cast-to-fp16 to fp32, the
     graph's fp16 inputs and outputs to fp32 (its "image" input stays uint8), and the
     export's value_info dropped (its shapes misled ORT's buffer reuse once retyped);
  2. ORT's BASIC passes run offline and saved (optimized_model_filepath): the If nodes
     inlined, the constants folded. BASIC writes only standard ONNX ops, so the file
     loads in any ORT; nothing past BASIC is saved.

Measured on Quark (M1 Ultra, CPU, one 1008 encoding): fp16 10.5 s under ORT 1.23.2,
32 s under 1.29, 42 s under Homebrew's 1.29 with ConstantFolding off; this file 7.3 s
under 1.23.2 and 8.0 s under Homebrew's. On a test portrait the decoder gave the same
instances, scores (to 0.001) and masks (IoU 1.0) for eight phrases from either encoding.

Run it in a venv with onnx and onnxruntime==1.23.2 (Winnow's release runtime; Python
3.13, there is no 1.23.2 wheel for 3.14):

    python3.13 -m venv /tmp/ortenv
    /tmp/ortenv/bin/pip install onnx onnxruntime==1.23.2
    /tmp/ortenv/bin/python tools/export_sam3_fp32.py \\
        "~/Library/Application Support/Winnow/Models/sam3-fp16-top16-1/sam3_image_encoder_fp16.onnx"

then tools/gen_model_catalog.sh for its catalog row and upload line. The file is about
1.95 GB, under protobuf's 2 GB limit for a single .onnx.

The weights are Meta's SAM 3 (the SAM License; THIRD_PARTY_NOTICES.md), converted.
"""
import os
import sys
import tempfile
from collections import Counter

import numpy as np
import onnx
import onnxruntime as ort
from onnx import TensorProto, numpy_helper

F16, F32 = TensorProto.FLOAT16, TensorProto.FLOAT


def to32(t):
    return numpy_helper.from_array(numpy_helper.to_array(t).astype(np.float32), t.name)


def retype(g):
    for i, t in enumerate(g.initializer):
        if t.data_type == F16:
            g.initializer[i].CopyFrom(to32(t))
    del g.value_info[:]
    for vi in list(g.input) + list(g.output):
        if vi.type.tensor_type.elem_type == F16:
            vi.type.tensor_type.elem_type = F32
    for n in g.node:
        for a in n.attribute:
            if n.op_type == "Cast" and a.name == "to" and a.i == F16:
                a.i = F32
            if a.type == onnx.AttributeProto.TENSOR and a.t.data_type == F16:
                a.t.CopyFrom(to32(a.t))
            if a.type == onnx.AttributeProto.GRAPH:
                retype(a.g)
            for sg in a.graphs:
                retype(sg)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    src = os.path.expanduser(sys.argv[1])
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
        root, "ReleaseExtras", "sam3_image_encoder_fp32.onnx")
    if ort.__version__ != "1.23.2":
        print(f"warning: onnxruntime {ort.__version__}, the release runtime is 1.23.2")

    m = onnx.load(src)
    retype(m.graph)
    with tempfile.TemporaryDirectory() as tmp:
        mid = os.path.join(tmp, "retyped.onnx")
        onnx.save(m, mid)
        so = ort.SessionOptions()
        so.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_BASIC
        so.optimized_model_filepath = out
        ort.InferenceSession(mid, so, providers=["CPUExecutionProvider"])

    o = onnx.load(out, load_external_data=False)
    ops = Counter(n.op_type for n in o.graph.node)
    f16 = sum(1 for t in o.graph.initializer if t.data_type == F16)
    domains = sorted({n.domain for n in o.graph.node})
    print(f"{out}: {os.path.getsize(out)} bytes, {len(o.graph.node)} nodes, "
          f"{ops.get('If', 0)} If, {f16} fp16 initializers, node domains {domains}")
    if ops.get("If", 0) or f16 or domains != [""]:
        sys.exit("error: the export is not the plain fp32 ONNX graph it should be")


if __name__ == "__main__":
    main()
