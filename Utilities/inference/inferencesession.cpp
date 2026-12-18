#include "Utilities/inference/inferencesession.h"
#include "Utilities/inference/ortbackend.h"

#include <QDateTime>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>

/* ---- InferenceNotice (inferencebackend.h) -------------------------------------------- */

namespace {
QMutex &noticeMutex()
{
    static QMutex m;
    return m;
}
std::function<void(const InferenceNotice &)> &noticeHandler()
{
    static std::function<void(const InferenceNotice &)> h;
    return h;
}
InferenceNotice &lastFailure()
{
    static InferenceNotice n;
    return n;
}
}   // namespace

void SetInferenceNoticeHandler(std::function<void(const InferenceNotice &)> handler)
{
    QMutexLocker lock(&noticeMutex());
    noticeHandler() = std::move(handler);
}

void PostInferenceNotice(const InferenceNotice &notice)
{
    std::function<void(const InferenceNotice &)> h;
    {
        QMutexLocker lock(&noticeMutex());
        if (notice.kind == InferenceNotice::Kind::Failed) lastFailure() = notice;
        h = noticeHandler();
    }
    if (h) h(notice);           // outside the lock: the handler only queues
}

InferenceNotice LastInferenceFailure()
{
    QMutexLocker lock(&noticeMutex());
    return lastFailure();
}

/*
    Backend selection lives here and nowhere else (the escape-hatch seam). For now every model
    runs on ONNX Runtime via OrtBackend; a future native backend would be chosen per model here.
*/
InferenceSession::InferenceSession(const QString &onnxPath, InferenceDevice pref,
                                   const QString &compileCacheDir,
                                   const FixedDims &fixedDims)
    : backend(std::make_unique<OrtBackend>(onnxPath, pref, compileCacheDir, fixedDims))
{
}

InferenceSession::~InferenceSession() = default;

bool InferenceSession::IsLoaded() const { return backend && backend->IsLoaded(); }

/* Mirrors the constructor's choice: while OrtBackend is the only backend, "a backend is
   compiled in" is exactly "ORT is compiled in". A future per-model backend choice updates
   both together. */
bool InferenceSession::BackendCompiledIn() { return OrtBackend::IsCompiledIn(); }

QString InferenceSession::FileStamp(const QString &path)
{
    const QFileInfo fi(path);
    return path + '|' + QString::number(fi.size()) + '|'
           + QString::number(fi.lastModified().toMSecsSinceEpoch());
}

bool InferenceSession::Run(const std::vector<std::string> &inNames,
                           const std::vector<Tensor> &inputs,
                           const std::vector<std::string> &outNames,
                           std::vector<Tensor> &outputs)
{
    return backend && backend->Run(inNames, inputs, outNames, outputs);
}

std::vector<std::string> InferenceSession::InputNames() const
{
    return backend ? backend->InputNames() : std::vector<std::string>{};
}

std::vector<std::string> InferenceSession::OutputNames() const
{
    return backend ? backend->OutputNames() : std::vector<std::string>{};
}

QString InferenceSession::BackendName() const
{
    return backend ? backend->BackendName() : QString("none");
}
