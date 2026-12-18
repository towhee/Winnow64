#include "Utilities/inference/ortbackend.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <QDir>
#include "Main/global.h"

/*
    ONNX Runtime backend. Everything ORT-specific is confined to this file. When WINNOW_HAVE_ORT
    is undefined (ORT not vendored yet / build option off) the whole file collapses to a stub so
    the app still builds and links -- IsLoaded() is false and Run() no-ops, exactly like a
    missing model.
*/

#ifdef WINNOW_HAVE_ORT

#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <QFileInfo>
#include <onnxruntime_cxx_api.h>
#include <onnxruntime_session_options_config_keys.h>
#ifdef Q_OS_MAC
#include <coreml_provider_factory.h>
#endif
#ifdef Q_OS_WIN
#include <dml_provider_factory.h>
#include <string>
#endif

namespace {
/* One process-wide ORT environment (thread-safe, created once). */
Ort::Env &ortEnv()
{
    static Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "Winnow");
    return env;
}

/* ORT wants the native path char type: wchar_t on Windows, char elsewhere. */
#ifdef Q_OS_WIN
std::wstring nativePath(const QString &p) { return p.toStdWString(); }
#else
std::string  nativePath(const QString &p) { return p.toStdString(); }
#endif

/*
    THE ACCELERATOR IS DEAD FOR THIS PROCESS. A Windows graphics driver reset under
    DirectML (DXGI_ERROR_DEVICE_REMOVED / _HUNG / _RESET, or the driver's "internal
    issue", 887A0020) leaves the D3D12 device unusable until Winnow restarts: every
    session on it fails, and a new one would too. Once seen, every model loads on the
    CPU. Only these codes: a CoreML run that fails for one model's ops says nothing about
    the next model, which still deserves the GPU.
*/
std::atomic<bool> gAcceleratorDead{false};
std::atomic<bool> gFellBackNoticed{false};

bool isDeviceLost(const QString &what)
{
    for (const char *code : {"887A0005", "887A0006", "887A0007", "887A0020"})
        if (what.contains(code, Qt::CaseInsensitive)) return true;
    return false;
}

bool isOutOfMemory(const std::exception &e)
{
    if (dynamic_cast<const std::bad_alloc *>(&e)) return true;
    const QString what = QString::fromUtf8(e.what());
    return what.contains("Failed to allocate", Qt::CaseInsensitive)
           || what.contains("bad_alloc") || what.contains("E_OUTOFMEMORY")
           || what.contains("8007000E", Qt::CaseInsensitive);
}

/* The model ran (or loads) on the CPU after the accelerator failed: tell the user once
   a process (InferenceNotice). */
void noticeFellBack(const QString &path, const QString &detail)
{
    if (gFellBackNoticed.exchange(true)) return;
    InferenceNotice n;
    n.kind = InferenceNotice::Kind::GpuFellBack;
    n.model = QFileInfo(path).fileName();
    n.detail = detail;
    PostInferenceNotice(n);
}

void noticeFailed(const QString &path, const QString &detail, bool oom)
{
    InferenceNotice n;
    n.kind = InferenceNotice::Kind::Failed;
    n.model = QFileInfo(path).fileName();
    n.detail = detail;
    n.outOfMemory = oom;
    PostInferenceNotice(n);
}
} // namespace

struct OrtBackend::Impl {
    Ort::Session session{nullptr};
    std::vector<std::string> inNames;
    std::vector<std::string> outNames;
    QString backend = "none";
    bool loaded = false;
    QString path;               // the model, for the issue log (Run has no other name)
    FixedDims dims;             // kept for a CPU session made after a failed run
    /* Run holds it shared (ORT's Run is thread-safe, decodes share a session);
       fallBackToCpu holds it exclusive while it swaps the session. */
    mutable std::shared_mutex swap;

    // the constructor's work, in a try there: see OrtBackend::OrtBackend
    void load(const QString &onnxPath, InferenceDevice pref,
              const QString &compileCacheDir, const FixedDims &fixedDims);
    Ort::SessionOptions baseOptions() const;
    void openSession(Ort::SessionOptions &so);          // throws
    bool onAccelerator() const { return backend != "CPU" && backend != "none"; }
    bool fallBackToCpu(const QString &why);             // caller holds swap exclusive
    bool runOnce(const std::vector<std::string> &inNames,
                 const std::vector<Tensor> &inputs,
                 const std::vector<std::string> &outNames,
                 std::vector<Tensor> &outputs, QString &err, bool &oom);
};

OrtBackend::OrtBackend(const QString &onnxPath, InferenceDevice pref,
                       const QString &compileCacheDir, const FixedDims &fixedDims)
    : d(std::make_unique<Impl>())
{
    if (G::isLogger) G::log("OrtBackend::OrtBackend", onnxPath);
    d->path = onnxPath;

    /*  NOTHING ESCAPES THE CONSTRUCTOR. Its callers build it inside std::call_once on a
        decode or develop thread, where a throw is std::terminate. The Env, the session
        options and the dimension overrides all throw Ort::Exception, and any allocation
        can throw bad_alloc: each leaves an unloaded backend, which every caller already
        handles as a missing model. */
    try {
        d->load(onnxPath, pref, compileCacheDir, fixedDims);
    } catch (const std::exception &e) {
        G::issueDedup("Error", QString("Model runtime could not be set up: ") + e.what(),
                      "OrtBackend", -1, onnxPath);
        d->loaded = false;
    }
}

void OrtBackend::Impl::load(const QString &onnxPath, InferenceDevice pref,
                            const QString &compileCacheDir, const FixedDims &fixedDims)
{
    /* Create the Env FIRST: it initializes ORT's logging manager, which the CoreML EP's
       HasNeuralEngine() probe consults via DefaultLogger(). Appending the EP before any Env
       exists makes ORT throw (OnnxRuntimeException) from inside the provider factory -- a raw
       C++ throw that bypasses the C-API status, so it must not be allowed to happen. */
    ortEnv();
    dims = fixedDims;
    Ort::SessionOptions so = baseOptions();

    /* Try the platform accelerator EP first; on any failure fall through to a plain CPU
       session (ORT runs every node on CPU when no EP claims it). Not after a driver
       reset (gAcceleratorDead). */
    if (pref != InferenceDevice::CPU && !gAcceleratorDead.load()) {
        try {
#ifdef Q_OS_MAC
            /* Map the requested device onto CoreML compute units. flags 0 lets CoreML
               use the full set (ANE -> GPU -> CPU), the right default for Auto/NPU. GPU
               forces the Apple GPU (Metal / MPSGraph) and excludes the ANE -- needed for
               graphs whose ops the ANE cannot service (e.g. FFT-based FFC blocks). It
               pairs the GPU compute-unit flag with the ML Program format, which supports
               the broader op set. Note this only sets the target device: ops the
               CoreML EP cannot map are still partitioned to the CPU EP regardless of
               the flag. */
            if (pref == InferenceDevice::GPU && !compileCacheDir.isEmpty()
                && QDir().mkpath(compileCacheDir)) {
                /* The same GPU + ML Program target as the flags below, through the
                   provider-options API, which is the only one that takes a compiled-
                   model cache. See the header. */
                so.AppendExecutionProvider("CoreML", {
                    {"ModelFormat", "MLProgram"},
                    {"MLComputeUnits", "CPUAndGPU"},
                    {"ModelCacheDirectory", compileCacheDir.toStdString()}});
                backend = "CoreML/GPU (cached)";
            }
            else {
                uint32_t coremlFlags = 0;
                const char *coremlName = "CoreML";
                if (pref == InferenceDevice::GPU) {
                    coremlFlags = COREML_FLAG_USE_CPU_AND_GPU | COREML_FLAG_CREATE_MLPROGRAM;
                    coremlName = "CoreML/GPU";
                }
                Ort::ThrowOnError(OrtSessionOptionsAppendExecutionProvider_CoreML(so,
                                                                                  coremlFlags));
                backend = coremlName;
            }
#elif defined(Q_OS_WIN)
            /* DirectML requires sequential execution and no memory pattern. */
            so.DisableMemPattern();
            so.SetExecutionMode(ORT_SEQUENTIAL);
            Ort::ThrowOnError(OrtSessionOptionsAppendExecutionProvider_DML(so, 0));
            backend = "DirectML";
#endif
        } catch (const std::exception &e) {
            /* Every ONNX model (raw denoise, LaMa, MI-GAN, depth, SigLIP) passes here:
               the one place their load and run failures are logged. Info: the CPU still
               runs it, only slower. */
            G::issueDedup("Info", QString("Model runs on the CPU, the GPU/NPU was not "
                          "available: ") + e.what(), "OrtBackend", -1, onnxPath);
            backend = "none";
        }
    }

    try {
        try {
            openSession(so);
        } catch (const std::exception &e) {
            /* The EP was accepted but the session would not initialize on it: DirectML
               on some Windows drivers fails here ("Exception during initialization",
               80004005) for a model the CPU runs fine. Once more on the CPU, rather
               than leave the feature without its model. */
            if (!onAccelerator()) throw;
            const QString what = QString::fromUtf8(e.what());
            if (isDeviceLost(what)) gAcceleratorDead.store(true);
            G::issueDedup("Warning", QString("Model runs on the CPU: the %1 could not "
                          "load it: %2").arg(backend, what), "OrtBackend", -1, onnxPath);
            backend = "none";
            Ort::SessionOptions cpu = baseOptions();
            openSession(cpu);
            noticeFellBack(onnxPath, what);
        }

        Ort::AllocatorWithDefaultOptions alloc;
        const size_t nIn = session.GetInputCount();
        for (size_t i = 0; i < nIn; ++i) {
            auto name = session.GetInputNameAllocated(i, alloc);
            inNames.emplace_back(name.get());
        }
        const size_t nOut = session.GetOutputCount();
        for (size_t i = 0; i < nOut; ++i) {
            auto name = session.GetOutputNameAllocated(i, alloc);
            outNames.emplace_back(name.get());
        }
        if (backend == "none") backend = "CPU";
        loaded = true;
    } catch (const std::exception &e) {         // Ort::Exception, bad_alloc
        G::issueDedup("Error", QString("Model could not be loaded: ") + e.what(),
                      "OrtBackend", -1, onnxPath);
        noticeFailed(onnxPath, QString::fromUtf8(e.what()), isOutOfMemory(e));
        loaded = false;
    }
}

Ort::SessionOptions OrtBackend::Impl::baseOptions() const
{
    Ort::SessionOptions so;
    so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    // C API: the C++ wrapper only gained this in newer ORT (Ubuntu ships 1.23)
    for (const auto &[name, value] : dims)
        Ort::ThrowOnError(Ort::GetApi().AddFreeDimensionOverrideByName(so, name.c_str(),
                                                                       value));
    return so;
}

void OrtBackend::Impl::openSession(Ort::SessionOptions &so)
{
    Ort::Env &env = ortEnv();
    const auto p = nativePath(path);
    try {
        session = Ort::Session(env, p.c_str(), so);
    } catch (const Ort::Exception &e) {
        /* Homebrew's ORT (1.29, the Qt Creator builds' runtime) throws a non-standard
           exception from ConstantFolding as it inlines an If node's branch -- SAM 3's
           image encoder -- which ORT reports only as "unknown exception in
           Initialize()". Microsoft's builds (the release dylib, the Python wheels)
           load the same model. Once more without that one pass: the If then runs as
           a node, a little slower (SAM 3's encoder: 42 s against 32 s on Quark). */
        if (!QString::fromUtf8(e.what()).contains("unknown exception in Initialize"))
            throw;
        so.AddConfigEntry(kOrtSessionOptionsDisableSpecifiedOptimizers, "ConstantFolding");
        session = Ort::Session(env, p.c_str(), so);
        G::issueDedup("Info", QString("Model loaded with constant folding off, which "
                      "failed in this ONNX Runtime: ") + e.what(), "OrtBackend", -1, path);
    }
}

bool OrtBackend::Impl::fallBackToCpu(const QString &why)
{
/*
    The accelerator failed a run: replace the session with a CPU one of the same model
    (same names, same fixed dims) and say so. The caller holds swap exclusive and
    retries the run. False when the CPU session will not load either; the backend is
    then unloaded and every later Run returns false at once.
*/
    if (isDeviceLost(why)) gAcceleratorDead.store(true);
    G::issueDedup("Warning", QString("Model now runs on the CPU: it failed on the %1: %2")
                  .arg(backend, why), "OrtBackend::Run", -1, path);
    const QString was = backend;
    try {
        session = Ort::Session{nullptr};        // release the GPU's copy first
        Ort::SessionOptions cpu = baseOptions();
        openSession(cpu);
        backend = "CPU";
        noticeFellBack(path, why);
        return true;
    } catch (const std::exception &e) {
        G::issueDedup("Error", QString("Model could not be loaded on the CPU after the "
                      "%1 failed: %2").arg(was, QString::fromUtf8(e.what())),
                      "OrtBackend::Run", -1, path);
        noticeFailed(path, QString::fromUtf8(e.what()), isOutOfMemory(e));
        backend = "none";
        loaded = false;
        return false;
    }
}

OrtBackend::~OrtBackend() = default;

bool OrtBackend::IsLoaded() const
{
    if (!d) return false;
    std::shared_lock<std::shared_mutex> lock(d->swap);
    return d->loaded;
}
std::vector<std::string> OrtBackend::InputNames() const { return d ? d->inNames : std::vector<std::string>{}; }
std::vector<std::string> OrtBackend::OutputNames() const { return d ? d->outNames : std::vector<std::string>{}; }
QString OrtBackend::BackendName() const
{
    if (!d) return QString("none");
    std::shared_lock<std::shared_mutex> lock(d->swap);
    return d->backend;
}

bool OrtBackend::Run(const std::vector<std::string> &inNames,
                     const std::vector<Tensor> &inputs,
                     const std::vector<std::string> &outNames,
                     std::vector<Tensor> &outputs)
{
    if (!IsLoaded()) return false;          // the load failure is already logged
    if (inNames.size() != inputs.size() || outNames.empty()) {
        G::issueDedup("Error", "Model run refused: the input names and tensors do not "
                      "match (caller bug)", "OrtBackend::Run", -1, d->path);
        return false;
    }
    for (const Tensor &t : inputs)
        if (!t.isConsistent()) {
            G::issueDedup("Error", "Model run refused: an input tensor's shape and data "
                          "disagree (caller bug)", "OrtBackend::Run", -1, d->path);
            return false;
        }

    QString err;
    bool oom = false;
    QString failedOn;
    {
        std::shared_lock<std::shared_mutex> lock(d->swap);
        if (!d->loaded) return false;
        if (d->runOnce(inNames, inputs, outNames, outputs, err, oom)) return true;
        failedOn = d->backend;
        if (!d->onAccelerator()) {
            G::issueDedup("Error", "Model run failed: " + err, "OrtBackend::Run", -1,
                          d->path);
            noticeFailed(d->path, err, oom);
            return false;
        }
    }
    /* Failed on the GPU/NPU: once more on the CPU. Several threads may get here from
       the same failure; the first swaps the session, the rest find it swapped. */
    G::issueDedup("Error", "Model run failed: " + err, "OrtBackend::Run", -1, d->path);
    {
        std::unique_lock<std::shared_mutex> lock(d->swap);
        if (!d->loaded) return false;
        if (d->backend == failedOn && !d->fallBackToCpu(err)) return false;
    }
    std::shared_lock<std::shared_mutex> lock(d->swap);
    if (!d->loaded) return false;
    if (d->runOnce(inNames, inputs, outNames, outputs, err, oom)) return true;
    G::issueDedup("Error", "Model run failed on the CPU too: " + err, "OrtBackend::Run",
                  -1, d->path);
    noticeFailed(d->path, err, oom);
    return false;
}

bool OrtBackend::Impl::runOnce(const std::vector<std::string> &inNames,
                               const std::vector<Tensor> &inputs,
                               const std::vector<std::string> &outNames,
                               std::vector<Tensor> &outputs, QString &err, bool &oom)
{
/*
    One forward pass on the current session; the caller holds swap (shared) and logs
    the failure, err saying what it was.
*/
    try {
        const Ort::MemoryInfo mem =
            Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);

        /* Wire buffers for the inputs that are not float (ElemType): converted here and
           kept alive until Run returns. A zero-element input (SAM 2.1's input_boxes with
           no box) still needs a non-null pointer. */
        std::vector<std::vector<Ort::Float16_t>> f16s;
        std::vector<std::vector<int64_t>> i64s;
        std::vector<std::vector<int32_t>> i32s;
        std::vector<std::vector<uint8_t>> u8s;
        std::vector<std::unique_ptr<bool[]>> bools;
        f16s.reserve(inputs.size()); i64s.reserve(inputs.size());
        i32s.reserve(inputs.size()); u8s.reserve(inputs.size());
        static float kEmpty = 0.0f;

        std::vector<Ort::Value> inVals;
        inVals.reserve(inputs.size());
        for (const Tensor &t : inputs) {
            const size_t n = t.data.size();
            switch (t.type) {
            case ElemType::F32:
                inVals.push_back(Ort::Value::CreateTensor<float>(
                    mem, n ? const_cast<float *>(t.data.data()) : &kEmpty, n,
                    t.shape.data(), t.shape.size()));
                break;
            case ElemType::F16: {
                f16s.emplace_back(n ? n : 1);
                for (size_t i = 0; i < n; ++i) f16s.back()[i] = Ort::Float16_t(t.data[i]);
                inVals.push_back(Ort::Value::CreateTensor<Ort::Float16_t>(
                    mem, f16s.back().data(), n, t.shape.data(), t.shape.size()));
                break;
            }
            case ElemType::I64: {
                i64s.emplace_back(n ? n : 1);
                for (size_t i = 0; i < n; ++i) i64s.back()[i] = int64_t(std::llround(t.data[i]));
                inVals.push_back(Ort::Value::CreateTensor<int64_t>(
                    mem, i64s.back().data(), n, t.shape.data(), t.shape.size()));
                break;
            }
            case ElemType::I32: {
                i32s.emplace_back(n ? n : 1);
                for (size_t i = 0; i < n; ++i) i32s.back()[i] = int32_t(std::lround(t.data[i]));
                inVals.push_back(Ort::Value::CreateTensor<int32_t>(
                    mem, i32s.back().data(), n, t.shape.data(), t.shape.size()));
                break;
            }
            case ElemType::U8: {
                u8s.emplace_back(n ? n : 1);
                for (size_t i = 0; i < n; ++i)
                    u8s.back()[i] = uint8_t(std::clamp(std::lround(t.data[i]), 0L, 255L));
                inVals.push_back(Ort::Value::CreateTensor<uint8_t>(
                    mem, u8s.back().data(), n, t.shape.data(), t.shape.size()));
                break;
            }
            case ElemType::Bool: {
                bools.emplace_back(new bool[n ? n : 1]);
                for (size_t i = 0; i < n; ++i) bools.back()[i] = t.data[i] != 0.0f;
                inVals.push_back(Ort::Value::CreateTensor<bool>(
                    mem, bools.back().get(), n, t.shape.data(), t.shape.size()));
                break;
            }
            }
        }

        std::vector<const char *> inN, outN;
        inN.reserve(inNames.size());
        outN.reserve(outNames.size());
        for (const std::string &s : inNames)  inN.push_back(s.c_str());
        for (const std::string &s : outNames) outN.push_back(s.c_str());

        auto outVals = session.Run(Ort::RunOptions{nullptr},
                                      inN.data(), inVals.data(), inVals.size(),
                                      outN.data(), outN.size());

        outputs.clear();
        outputs.resize(outVals.size());
        for (size_t i = 0; i < outVals.size(); ++i) {
            if (!outVals[i].IsTensor()) {
                err = "an output is not a tensor";
                outputs.clear();
                return false;
            }
            const auto info = outVals[i].GetTensorTypeAndShapeInfo();
            outputs[i].shape = info.GetShape();
            const size_t n = static_cast<size_t>(info.GetElementCount());
            /* Every output comes back as float, whatever its wire type (ElemType). */
            std::vector<float> &dst = outputs[i].data;
            switch (info.GetElementType()) {
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: {
                const Ort::Float16_t *s = outVals[i].GetTensorData<Ort::Float16_t>();
                dst.resize(n);
                for (size_t k = 0; k < n; ++k) dst[k] = s[k].ToFloat();
                outputs[i].type = ElemType::F16;
                break;
            }
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64: {
                const int64_t *s = outVals[i].GetTensorData<int64_t>();
                dst.assign(s, s + n);
                outputs[i].type = ElemType::I64;
                break;
            }
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32: {
                const int32_t *s = outVals[i].GetTensorData<int32_t>();
                dst.assign(s, s + n);
                outputs[i].type = ElemType::I32;
                break;
            }
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8: {
                const uint8_t *s = outVals[i].GetTensorData<uint8_t>();
                dst.assign(s, s + n);
                outputs[i].type = ElemType::U8;
                break;
            }
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL: {
                const bool *s = outVals[i].GetTensorData<bool>();
                dst.resize(n);
                for (size_t k = 0; k < n; ++k) dst[k] = s[k] ? 1.0f : 0.0f;
                outputs[i].type = ElemType::Bool;
                break;
            }
            default: {
                const float *src = outVals[i].GetTensorData<float>();
                dst.assign(src, src + n);
                outputs[i].type = ElemType::F32;
                break;
            }
            }
        }
        return true;
    } catch (const std::exception &e) {         // Ort::Exception, bad_alloc
        err = QString::fromUtf8(e.what());
        oom = isOutOfMemory(e);
        outputs.clear();
        return false;
    }
}

bool OrtBackend::IsCompiledIn() { return true; }

#else  // !WINNOW_HAVE_ORT -- stub so the layer builds without ONNX Runtime.

struct OrtBackend::Impl {};

OrtBackend::OrtBackend(const QString &onnxPath, InferenceDevice, const QString &,
                       const FixedDims &)
{
    if (G::isLogger) G::log("OrtBackend::OrtBackend (ORT not built in)", onnxPath);
    qWarning("OrtBackend: built without ONNX Runtime (WINNOW_HAVE_ORT off); "
             "neural inference disabled for %s", onnxPath.toUtf8().constData());
}
OrtBackend::~OrtBackend() = default;
bool OrtBackend::IsLoaded() const { return false; }
bool OrtBackend::Run(const std::vector<std::string> &, const std::vector<Tensor> &,
                     const std::vector<std::string> &, std::vector<Tensor> &) { return false; }
std::vector<std::string> OrtBackend::InputNames() const { return {}; }
std::vector<std::string> OrtBackend::OutputNames() const { return {}; }
QString OrtBackend::BackendName() const { return "none"; }
bool OrtBackend::IsCompiledIn() { return false; }

#endif // WINNOW_HAVE_ORT
