#ifndef INFERENCEBACKEND_H
#define INFERENCEBACKEND_H

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include <QString>

/*
    Unified model-inference seam. Every Winnow feature that runs a neural model (raw denoise,
    masks, generative fill, ...) talks to an InferenceBackend, never to a concrete runtime. The
    default backend is OrtBackend (ONNX Runtime, with the CoreML EP on macOS -> Apple Neural
    Engine, DirectML on Windows, CPU everywhere as the fallback). This abstract class is the
    escape hatch: a native CoreMLBackend (or any other) can be dropped in later -- e.g. for the
    generative-fill model where maximal ANE utilisation matters -- without touching callers.

    See notes/Documentation.txt "INFERENCE" and the plan
    let-s-add-the-denoise-sequential-crown.md. This deliberately supersedes the old cv::dnn /
    "no onnxruntime" approach for new models; the existing cv::dnn predictors keep working and
    migrate opportunistically.

    Header is runtime-agnostic on purpose: it pulls in NO onnxruntime headers, so the whole app
    can include it. All ORT contact is confined to ortbackend.cpp (PIMPL), and the layer builds
    and links even when ORT is absent (IsLoaded() then returns false and Run() is a no-op).
*/

/* Where the caller would like the model to run. Auto lets the backend pick the best available
   (NPU -> GPU -> CPU). The backend downgrades silently if a preference is unavailable. */
enum class InferenceDevice { Auto, NPU, GPU, CPU };

/*
    Pin a model's SYMBOLIC input dimensions to fixed values at session creation (ORT's
    free-dimension override), e.g. {{"H", 512}, {"W", 512}}. A model exported with dynamic
    axes then compiles as a static graph without re-exporting or re-hashing the file.
    CoreML needs this: with a dynamic shape the ML Program re-specialises on first use
    (~2 s for PMRID) and the older NeuralNetwork format splits the graph. Every Run must
    then feed exactly those dimensions. Empty = leave the model's shapes as exported.
*/
using FixedDims = std::vector<std::pair<std::string, int64_t>>;

/*
    The element type a model's input or output has ON THE WIRE. A Tensor always carries
    its values as float in `data`; the backend converts at the boundary, so callers never
    handle half floats or integer buffers. F32 is the default and what every model before
    the greycard mask trials used. The others exist for graphs that will not take float:
    SAM 3's image encoder takes uint8, the SAM 2.1 decoder int64 labels, SAM 3's decoder
    bool masks and int64 labels; float16 for half-precision graphs. An integer type's values
    are rounded; Bool is value != 0. Outputs are always returned as float, with `type`
    set to what the model gave.
*/
enum class ElemType { F32, F16, I64, I32, U8, Bool };

/*
    A dense tensor in row-major order over `shape` (typically NCHW, e.g. {1,4,H,W}), its
    values held as float whatever its wire type (ElemType). Inputs and outputs are passed
    as named tensors so a model's I/O can be addressed without hard-coding positions.
*/
struct Tensor {
    std::vector<int64_t> shape;
    std::vector<float>   data;
    ElemType             type = ElemType::F32;

    int64_t count() const {
        if (shape.empty()) return 0;
        int64_t n = 1;
        for (int64_t d : shape) n *= d;
        return n;
    }
    bool isConsistent() const { return static_cast<int64_t>(data.size()) == count(); }
};

class InferenceBackend
{
public:
    virtual ~InferenceBackend() = default;

    /* True once a model is loaded and ready. False if the runtime is unavailable (ORT not
       built in) or the model failed to load -- callers then no-op, matching the existing
       warn-if-absent model convention. */
    virtual bool IsLoaded() const = 0;

    /* Run one forward pass. inputs are matched to inNames positionally (inNames[i] names
       inputs[i]); outputs are filled in outNames order. Returns false on any failure (not
       loaded, shape/name mismatch, runtime error) without throwing. */
    virtual bool Run(const std::vector<std::string> &inNames,
                     const std::vector<Tensor> &inputs,
                     const std::vector<std::string> &outNames,
                     std::vector<Tensor> &outputs) = 0;

    /* Model I/O names discovered at load, so callers/tilers need not hard-code them. */
    virtual std::vector<std::string> InputNames() const = 0;
    virtual std::vector<std::string> OutputNames() const = 0;

    /* Human-readable active backend for logging: "CoreML", "DirectML", "CPU", or "none". */
    virtual QString BackendName() const = 0;
};

/*
    WHAT THE USER IS TOLD. A model that cannot use the accelerator, or cannot run at all,
    is a delay or a failure the user must hear about (CLAUDE.md: any delay is announced),
    but the inference layer runs on decode and develop threads and knows nothing of the
    window. So it posts an InferenceNotice; the app installs one handler at startup
    (MW::onInferenceNotice) that queues it to the GUI thread and shows a popup.

      GpuFellBack  the GPU/NPU would not load the model, or failed while running it (a
                   Windows graphics driver reset under DirectML, 887A0005 / 887A0020).
                   The model now runs on the CPU: it works, slower. Posted once per
                   process, not per model: after a driver reset every DirectML session is
                   dead, so every later model goes straight to the CPU (OrtBackend).
      Failed       the model did not load or run even on the CPU. outOfMemory: the
                   runtime could not allocate (std::bad_alloc, or ORT's own "Failed to
                   allocate").

    LastInferenceFailure() keeps the newest Failed notice, so a panel that only learns
    "it did not run" (Assess, the Raw panel) can still say why.
*/
struct InferenceNotice
{
    enum class Kind { None, GpuFellBack, Failed };
    Kind kind = Kind::None;
    QString model;              // the .onnx file name, no folder
    QString detail;             // the runtime's own message
    bool outOfMemory = false;
};
void SetInferenceNoticeHandler(std::function<void(const InferenceNotice &)> handler);
void PostInferenceNotice(const InferenceNotice &notice);    // any thread
InferenceNotice LastInferenceFailure();                     // Kind::None when none

#endif // INFERENCEBACKEND_H
