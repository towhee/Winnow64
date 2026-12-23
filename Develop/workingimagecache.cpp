#include "Develop/workingimagecache.h"
#include "Develop/outputlook.h"
#include "Utilities/versionkey.h"
#include "Develop/develop.h"
#include "Develop/outputtransform.h"
#include "Develop/cameraprofilestore.h"
#include "Develop/cameraprofile.h"
#include "Develop/areashrink.h"
#include "Develop/Layers/pixellayer.h"
#include <QImage>
#include <QElapsedTimer>
#include <QtConcurrent>
#include <QThreadPool>
#include <QFuture>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>

namespace {

/* Fold one Apply's stage split into a render's [DevTime] buckets. ADDS, so the stack
   path can call it for the base and every scope's layer. */
void addStageTimings(WorkingImageCache::RenderTimings &r, const Develop::StageTimings &s)
{
    r.setupMs    += s.setupMs;
    r.profileMs  += s.profileMs;
    r.denoiseMs  += s.denoiseMs;
    r.pointMs    += s.pointMs;
    r.textureMs  += s.textureMs;
    r.clarityMs  += s.clarityMs;
    r.dehazeMs   += s.dehazeMs;
    r.vignetteMs += s.vignetteMs;
    r.sharpenMs  += s.sharpenMs;
    r.blurMs     += s.blurMs;
    r.grainMs    += s.grainMs;
}

} // namespace

/*
    Attach the camera profile the params name, so the render uses it.

    THIS IS THE CALL SITE the whole profile feature hangs off. A profile is an EDIT, not
    part of the decode, so it is resolved HERE -- against pixels already in the cache --
    rather than baked in by RawColor. That is the point of the camera-native cache
    boundary: changing profile is a re-render, never a re-decode.

    Resolved every render rather than cached on the image: the lookup is a hash hit on a
    profile parsed once per session, and the alternative is a stale profile surviving on a
    WorkingImage after the user picked a different one. Cleared FIRST for the same reason,
    so the "no profile" case cannot inherit the last one.

    A name that no longer resolves leaves the profile null and the image renders with the
    built-in matrix. That is deliberate and it is not silent: the panel resolves the same
    name and shows the reason.
*/
void WorkingImageCache::AttachProfile(WorkingImage &img, const EditParams &p)
{
    img.cam.profile.reset();
    if (!img.cam.valid) return;

    /* CameraNative only. The Apple Core Image engine now carries a valid cam too (for the
       white balance readout), but its pixels arrive with Core Image's own profile already
       applied and tagged kWorking -- attaching a DCP there would layer a second input
       profile on an image that has one. cam.valid alone no longer distinguishes the two.
       Reachable without the (disabled) profile row: a pasted preset, or a sidecar written
       while the Winnow engine was selected. */
    if (img.space != ColorSpaceMath::ColorSpace::CameraNative) return;
    img.cam.profile = CameraProfileStore::instance().resolve(img.cam, p.cameraProfile);

    /* AS SHOT IS PROFILE-DEPENDENT. asShotK/asShotTint were solved at decode against the
       built-in per-model matrix (WhiteBalance::resolveAsShot); this profile replaces that
       matrix, so the temperature the file was balanced for is a different number
       under it.
       Re-solve, or picking a profile would move the rendering without moving the reading
       -- and relativeGains anchors on these two values, so a stale pair would also stop
       "as shot" being an exact no-op. A profile with no usable ColorMatrix leaves them as
       they were, which is the built-in answer and the right fallback. */
    if (img.cam.profile) CameraProfile::resolveAsShot(*img.cam.profile, img.cam);
}

namespace {
void attachProfile(WorkingImage &img, const EditParams &p)
{
    WorkingImageCache::AttachProfile(img, p);
}
} // namespace

WorkingImageCache &WorkingImageCache::instance()
{
    static WorkingImageCache cache;
    return cache;
}

qint64 WorkingImageCache::bytesOf(const WorkingImage &work)
{
    /* Pixel buffer dominates; the struct itself is negligible. */
    return static_cast<qint64>(work.rgb.size()) * static_cast<qint64>(sizeof(float));
}

void WorkingImageCache::put(const QString &key,
                            const std::shared_ptr<const WorkingImage> &work)
{
    const QString fPath = VersionKey::sourceOf(key);    // see KEYED BY SOURCE in the header
    if (fPath.isEmpty() || !work || !work->isValid()) return;
    const QString ek = entryKey(fPath, work->rawRenderTag);

    QMutexLocker lock(&mutex);
    if (!enabled) return;

    /* Replace any existing entry (e.g. re-decode of the same path and renderer). */
    auto it = entries.find(ek);
    if (it != entries.end()) {
        totalBytes -= it->bytes;
        lru.removeOne(ek);
    }

    Entry e;
    e.work = work;
    e.bytes = bytesOf(*work);
    e.source = fPath;
    entries.insert(ek, e);
    lru.append(ek);              // most-recently-used at the back
    totalBytes += e.bytes;

    evictLocked();
}

QString WorkingImageCache::findLocked(const QString &source, const QString &tag) const
{
    const QString exact = entryKey(source, tag);
    if (entries.contains(exact)) return exact;
    const QString untagged = entryKey(source, QString());
    if (entries.contains(untagged)) return untagged;
    return QString();
}

std::shared_ptr<const WorkingImage> WorkingImageCache::get(const QString &key,
                                                           const QString &rawTag)
{
    const QString fPath = VersionKey::sourceOf(key);
    QMutexLocker lock(&mutex);
    const QString ek = findLocked(fPath, rawTag);
    if (ek.isEmpty()) return nullptr;
    touchLocked(ek);
    return entries.value(ek).work;
}

bool WorkingImageCache::contains(const QString &key, const QString &rawTag) const
{
    QMutexLocker lock(&mutex);
    return !findLocked(VersionKey::sourceOf(key), rawTag).isEmpty();
}

void WorkingImageCache::remove(const QString &key)
{
    const QString fPath = VersionKey::sourceOf(key);
    QMutexLocker lock(&mutex);
    for (auto it = entries.begin(); it != entries.end(); ) {
        if (it->source == fPath) {
            totalBytes -= it->bytes;
            lru.removeOne(it.key());
            it = entries.erase(it);
        }
        else ++it;
    }
}

void WorkingImageCache::clear()
{
    QMutexLocker lock(&mutex);
    entries.clear();
    lru.clear();
    totalBytes = 0;
}

void WorkingImageCache::setMaxBytes(qint64 bytes)
{
    QMutexLocker lock(&mutex);
    budget = bytes > 0 ? bytes : 0;
    evictLocked();
}

qint64 WorkingImageCache::maxBytes() const
{
    QMutexLocker lock(&mutex);
    return budget;
}

qint64 WorkingImageCache::currentBytes() const
{
    QMutexLocker lock(&mutex);
    return totalBytes;
}

int WorkingImageCache::count() const
{
    QMutexLocker lock(&mutex);
    return entries.size();
}

void WorkingImageCache::setEnabled(bool on)
{
    QMutexLocker lock(&mutex);
    enabled = on;
    if (!enabled) {
        entries.clear();
        lru.clear();
        totalBytes = 0;
    }
}

bool WorkingImageCache::isEnabled() const
{
    QMutexLocker lock(&mutex);
    return enabled;
}

void WorkingImageCache::touchLocked(const QString &fPath)
{
    /* Move to the most-recently-used end. */
    lru.removeOne(fPath);
    lru.append(fPath);
}

void WorkingImageCache::evictLocked()
{
    /* Trim from the least-recently-used front while over budget, but never evict the last
       (most-recently-used) entry: the image being edited must stay resident even if it alone
       exceeds the budget. */
    int i = 0;
    while (totalBytes > budget && i < lru.size() - 1) {
        // the Develop image stays resident, under every renderer it was decoded with
        if (entries.value(lru.at(i)).source == pinned) { ++i; continue; }
        const QString victim = lru.takeAt(i);
        auto it = entries.find(victim);
        if (it != entries.end()) {
            totalBytes -= it->bytes;
            entries.erase(it);
        }
    }
}

void WorkingImageCache::setPinned(const QString &key)
{
    QMutexLocker lock(&mutex);
    pinned = key.isEmpty() ? QString() : VersionKey::sourceOf(key);
    evictLocked();
}

bool WorkingImageCache::render(const WorkingImage &work, const EditParams &edit, QImage &out,
                               RenderTimings *timings, OutDepth depth, Space space,
                               WorkingImage *scratch, const OutputTransform::Proof *proof)
{
    if (!work.isValid()) return false;

    OutputTransform output;
    /* One place decides the final quantisation, color space AND view transform, for both
       paths below. The view transform is a whole-image property, so it comes from the
       params being rendered rather than from any per-mask scope. */
    const OutputTransform::ViewTransform view =
        OutputTransform::ViewFromInt(edit.viewTransform);
    auto toImage = [&output, depth, space, view, proof](const WorkingImage &src,
                                                        QImage &dst) {
        return depth == OutDepth::Sixteen ? output.ToImage16(src, dst, space, view)
                                          : output.ToImage(src, dst, space, view, proof);
    };

    /* Identity edit: no Develop, no copy -- transform the cached image straight to
       QImage.

       EXCEPT for camera-native pixels. The input profile is NOT an edit (see
       Develop::Apply, which converts BEFORE its own identity early-out): a raw arrives
       in sensor primaries and has to be converted whatever the params say. Skipping it
       does not fail loudly -- ColorSpaceMath::matrix returns the IDENTITY for
       CameraNative, so OutputTransform quietly renders sensor data, which reads as the
       green cast of an unbalanced raw. The cached entry stays pristine, so the
       conversion runs on a copy (the caller's scratch when it offered one). */
    /* A file with a GAIN TABLE MAP is not identity-shortcut: its default rendering
       includes its embedded profile and that profile's curve (CameraProfileStore::
       defaultsToEmbedded), which only the develop path below attaches. */
    if (edit.isIdentity() && !work.cam.gainMap) {
        QElapsedTimer t;
        if (timings) t.start();
        if (work.space == ColorSpaceMath::ColorSpace::CameraNative) {
            WorkingImage cnvLocal;
            WorkingImage &converted = scratch ? *scratch : cnvLocal;
            assignReusing(converted, work);
            if (timings) timings->copyMs = t.restart();
            Develop::ToWorkingSpace(converted);
            if (timings) timings->developMs = t.restart();
            const bool ok = toImage(converted, out);
            if (timings) timings->toImageMs = t.restart();
            cnvLocal = WorkingImage();       // freed where it is counted (see outFreeMs)
            if (timings) timings->outFreeMs = t.elapsed();
            return ok;
        }
        const bool ok = toImage(work, out);
        if (timings) timings->toImageMs = t.elapsed();
        return ok;
    }

    /* Non-identity: Develop mutates in place, so work on a copy and leave the cached
       (pre-develop) entry pristine for the next slider value. */
    QElapsedTimer t;
    if (timings) t.start();
    WorkingImage devLocal;
    WorkingImage &developed = scratch ? *scratch : devLocal;
    assignReusing(developed, work);
    attachProfile(developed, edit);
    if (timings) timings->copyMs = t.restart();
    Develop develop;
    Develop::StageTimings stage;
    develop.Apply(developed, edit, timings ? &stage : nullptr);
    if (timings) {
        timings->developMs = t.restart();
        addStageTimings(*timings, stage);
    }
    const bool ok = toImage(developed, out);
    if (timings) timings->toImageMs = t.restart();
    /* Free a LOCALLY-allocated working copy where it is counted, not silently on return
       -- see the outFreeMs note in RenderTimings. A scratch-backed one is kept for the
       next tick and costs nothing here, which is the whole point: this free measured
       62 ms per tick on a 6.7 MP proxy. */
    devLocal = WorkingImage();
    if (timings) timings->outFreeMs = t.elapsed();
    return ok;
}

namespace {
/* Data-parallel pixel loop (mirrors Develop::parallelFor, which is file-local there). fn(i0,i1)
   processes a disjoint half-open pixel slice. */
template <class F>
inline void maskParallelFor(size_t n, F fn)
{
    const int maxThreads = qMax(1, QThreadPool::globalInstance()->maxThreadCount());
    const size_t kMinPerChunk = 1u << 16;
    if (maxThreads == 1 || n < kMinPerChunk * 2) { fn(size_t(0), n); return; }
    const int chunks = int(qMin<size_t>(maxThreads, (n + kMinPerChunk - 1) / kMinPerChunk));
    const size_t per = (n + chunks - 1) / chunks;
    QVector<QFuture<void>> futures;
    futures.reserve(chunks);
    for (int k = 0; k < chunks; ++k) {
        const size_t i0 = size_t(k) * per;
        const size_t i1 = qMin(n, i0 + per);
        if (i0 >= i1) break;
        futures.append(QtConcurrent::run(QThreadPool::globalInstance(), [fn, i0, i1]{ fn(i0, i1); }));
    }
    for (QFuture<void> &f : futures) f.waitForFinished();
}
} // namespace

/* ---- Masked-scope blend space (A/B, one flag to flip + revert) ----
   A (kPerceptualMaskBlend = false): lerp the masked scope in SCENE-LINEAR light -- physically
   faithful, but a STRONG masked adjustment's visible falloff is front-loaded because the display
   gamma steepens it near coverage m=1 (a linear feather then reads abrupt at the size edge).
   B (true, current): lerp in a PERCEPTUAL (gamma 2.2) space, so the DISPLAYED brightness tracks m
   ~linearly and a feather reads evenly. Only feather-transition pixels (0<m<1) pay the pow; m<=0 is
   a skip and m>=1 a copy (numerically identical to the old blend at those ends). */
namespace {
inline constexpr bool kPerceptualMaskBlend = true;
inline float maskEnc(float x) { return x <= 0.0f ? 0.0f : std::pow(x, 1.0f / 2.2f); }  // linear->perc
inline float maskDec(float y) { return y <= 0.0f ? 0.0f : std::pow(y, 2.2f); }         // perc->linear
}

/* One pixel with the metadata work has once it is developed: the input stage puts a
   profile's look on the image. Base's adjustments change none of it. */
static WorkingImage developedDot(const WorkingImage &work, const EditParams &base)
{
    WorkingImage dot;
    copyMetadata(dot, work);
    dot.width = dot.height = 1;
    dot.rgb.assign(3, 0.18f);
    dot.statSlot.reset();
    attachProfile(dot, base);
    Develop().Apply(dot, EditParams());
    /* A look that came on the image itself outlives a develop only if that edits
       something, which this one did not. */
    if (!dot.look && !base.isIdentity()) dot.look = work.look;
    return dot;
}

OutputTransform::Inverse WorkingImageCache::LayerTone(const WorkingImage &work,
                                                      const EditParams &base)
{
    return OutputTransform::Inverse(developedDot(work, base),
                                    OutputTransform::ViewFromInt(base.viewTransform));
}

/* acc as the floor's picture, as large as work and placed as it is. */
static bool startFromFloor(WorkingImage &acc, const WorkingImage &work,
                           const EditParams &base, const WorkingImageCache::Floor &floor)
{
    const WorkingImage dot = developedDot(work, base);
    const OutputTransform::Inverse tone(dot, OutputTransform::ViewFromInt(base.viewTransform));
    copyMetadata(acc, dot);
    acc.width = work.width;
    acc.height = work.height;
    acc.rgb.resize(size_t(acc.width) * size_t(acc.height) * 3);
    acc.display.reset();
    acc.looked.reset();
    acc.retouched = true;
    const bool patch = work.frameW > 0 && work.frameH > 0;
    const int fw = patch ? work.frameW : work.width, fh = patch ? work.frameH : work.height;
    const QRect window = patch ? QRect(work.frameX, work.frameY, work.width, work.height)
                               : QRect();
    if (!floor.fill(acc.rgb.data(), fw, fh, window, tone)) return false;

    /* Do its pixels have the profile's LookTable in them (WorkingImage::looked)? */
    if (!floor.beforeLook && acc.look && acc.look->hasLookTable()) {
        std::vector<unsigned char> &looked = WritableLooked(acc);
        std::fill(looked.begin(), looked.end(), uchar(255));
    }

    /* The frame's statistics are the picture's, not the photo's: the proxy, the settle
       render and a patch of it must all measure the same. A patch cannot make the larger
       one from its own pixels. */
    auto sampleOf = [&](int longEdge) {
        const double f = std::min(1.0, double(longEdge) / std::max(fw, fh));
        auto s = std::make_shared<WorkingImage>();
        copyMetadata(*s, dot);
        s->width = std::max(1, int(fw * f + 0.5));
        s->height = std::max(1, int(fh * f + 0.5));
        s->rgb.resize(size_t(s->width) * size_t(s->height) * 3);
        s->statSlot.reset();
        s->statSample = true;
        s->frameX = s->frameY = s->frameW = s->frameH = 0;
        return floor.fill(s->rgb.data(), s->width, s->height, QRect(), tone)
                   ? std::shared_ptr<const WorkingImage>(s) : nullptr;
    };
    acc.statSlot = std::make_shared<StatSampleSlot>();
    acc.statSlot->sample = sampleOf(Develop::kStatSampleLong);
    if (patch) acc.statSlot->local = sampleOf(Develop::kLocalSampleLong);
    return true;
}

/* What of acc takes no LookTable, for a layer about to be laid on it. */
static PixelLayer::LookShares lookShares(const WorkingImage &acc)
{
    const size_t n = size_t(acc.width) * size_t(acc.height);
    PixelLayer::LookShares s;
    if (acc.display && acc.display->size() == n) s.display = acc.display->data();
    if (acc.looked && acc.looked->size() == n) s.looked = acc.looked->data();
    return s;
}

/* Which output steps the pixels of a layer just laid on acc still have to take: none of
   the photo's for a pasted one and for paint, on any layer; all but its LookTable for a
   copy of the photo, and all of them for a baked picture made before the LookTable. */
static void markLayer(WorkingImage &acc, const WorkingImageCache::StackScope &L,
                      const float *mask)
{
    auto mark = [&](std::vector<unsigned char> &plane, unsigned char to,
                    unsigned char toPaint) {
        PixelLayer::markDisplay(plane, acc.width, acc.height, *L.pixels, mask, L.opacity,
                                to, toPaint);
    };
    const bool copied = L.pixels->fromPhoto;
    if (!copied || acc.display || !L.pixels->painted.empty())
        mark(WritableDisplay(acc), copied ? 0 : 255, 255);
    const bool looked = copied && !L.pixels->beforeLook;
    if (acc.looked || (looked && acc.look && acc.look->hasLookTable()))
        mark(WritableLooked(acc), looked ? 255 : 0, 0);
}

bool WorkingImageCache::renderStack(const WorkingImage &work, const EditParams &base,
                                    const std::vector<StackScope> &scopes,
                                    QImage &out, RenderTimings *timings, OutDepth depth,
                                    Space space, StackResume *resume,
                                    const OutputTransform::Proof *proof,
                                    const UnderLayers &underLayers, const Floor &floor)
{
    if (!work.isValid()) return false;
    const size_t n = size_t(work.width) * size_t(work.height);

    QElapsedTimer t;
    if (timings) t.start();
    Develop develop;

    /* Sub-stage probe (diagnostic only; see RenderTimings). `sub` is restarted around
       each of the three kinds of work so a [DevTime] line can say whether a params drag
       is dominated by the full-frame COPIES, the develop pass or the blend. */
    QElapsedTimer sub;
    if (timings) sub.start();

    /* Accumulator = Global applied globally. Owned (mutable) so scopes can blend into it.
       RESUMED: the caller already holds the accumulator as it stood before scope `start`
       -- everything below it is unchanged -- so start there and skip the base develop and
       every scope beneath. Copied, not aliased: the blends below mutate it.

       The copy refills a caller-owned SCRATCH buffer when one is offered, so the hot path
       neither allocates nor frees ~w*h*12 bytes per tick (see StackResume). */
    WorkingImage accLocal;
    WorkingImage &acc = (resume && resume->accScratch) ? *resume->accScratch : accLocal;

    /* The first pixel layer, under which the heals run (scopes.size() = none). */
    size_t lowest = 0;
    while (lowest < scopes.size() && !scopes[lowest].pixels) ++lowest;
    const OutputTransform::ViewTransform view =
        OutputTransform::ViewFromInt(base.viewTransform);

    size_t first = 0;
    /* A prefix is healed or not yet. One taken at this index when a pixel layer stood
       there (or below) is no use now that none does. */
    const bool resumed = resume && resume->prefix && resume->prefix->isValid()
                         && resume->start <= scopes.size()
                         && (floor ? resume->prefix->retouched
                             : (!resume->prefix->retouched || lowest <= resume->start)
                               && (resume->prefix->retouched || lowest >= resume->start))
                         && size_t(resume->prefix->width) * size_t(resume->prefix->height) == n;
    if (resumed) {
        assignReusing(acc, *resume->prefix);
        /* NO attachProfile here. The prefix is the accumulator as it stood AFTER the base
           develop, so stage 0 -- the profile's matrix and its HueSatMap -- is already in
           these pixels. Attaching the profile again would hand it to the scope layers
           below, which re-apply it. See the note at the end of Develop::Apply. */
        if (timings) timings->stackCopyMs += sub.restart();
        first = resume->start;
    }
    else if (floor) {
        if (!startFromFloor(acc, work, base, floor)) return false;
        if (timings) timings->stackCopyMs += sub.restart();
    }
    else {
        assignReusing(acc, work);
        attachProfile(acc, base);
        if (timings) timings->stackCopyMs += sub.restart();
        /* Unconditional: Apply's OWN identity early-out still runs stage 0 (the input
           profile), which is not an edit -- camera-native pixels have to reach the
           working space whatever the base params say, or OutputTransform renders sensor
           data (a green cast, since CameraNative has no conversion matrix). For an
           already-converted image the call costs a tag test. */
        Develop::StageTimings stage;
        develop.Apply(acc, base, timings ? &stage : nullptr);
        if (timings) {
            timings->baseApplyMs = sub.restart();
            timings->stackApplyMs += timings->baseApplyMs;
            addStageTimings(*timings, stage);
        }
    }
    if (timings) {
        timings->resumeStart  = resumed ? int(resume->start) : -1;
        timings->stackScopes  = int(scopes.size());
        timings->hadPrefix    = resume && resume->prefix;
        timings->hadLayer     = resume && resume->layer;
    }

    /* The locally-allocated layer buffer lives OUTSIDE the loop so scopes 2..N refill it
       instead of each allocating and releasing its own. That matters only on the path
       with no scratch -- the full-res settle render -- and there it is not small: at
       9600x6376 a layer is ~735 MB, and [DevTime] measured `free 1735` ms across two
       scopes, ~870 ms per buffer. (An isolated benchmark frees the same 735 MB in ~0 ms;
       the cost is memory PRESSURE, not size, and only shows with the image cache, the
       source image and the mask buffers all resident. Do not re-test this in isolation
       and conclude it is free.) */
    WorkingImage layLocal;

    /* Display colors to this photo's scene light. Made at the first layer met, when acc
       has been through the base develop and carries the profile's look. */
    OutputTransform::Inverse tone;
    bool haveTone = false;

    for (size_t i = first; i < scopes.size(); ++i) {
        const StackScope &L = scopes[i];
        const bool masked = L.mask && !L.mask->empty();
        if (masked && L.mask->size() != n) continue;   // malformed mask: skip the scope

        if (L.pixels && !haveTone) {
            tone = OutputTransform::Inverse(acc, view);
            haveTone = true;
        }
        /* Before the capture, so the prefix handed back is healed already and a drag of
           this layer does not heal (or lens-blur) the photo again on every tick. */
        if (L.pixels && !acc.retouched) {
            if (underLayers) underLayers(acc);
            acc.retouched = true;
            if (timings) timings->stackBlendMs += sub.restart();
        }
        if (timings) {
            timings->reachedMs.resize(i + 1, 0);
            timings->reachedMs[i] = t.elapsed();
        }

        /* Hand back the accumulator as it stands BEFORE this scope blends into it -- that
           is precisely what a later re-render of this scope alone needs to resume from.
           Taken here, before any mutation. When we resumed AT this scope the caller's own
           prefix is still untouched, so re-share it instead of copying it. */
        const bool capture = resume && i == resume->capture;
        if (capture) {
            /* Untouched, unless the heals have just run on the copy. */
            if (resumed && i == resume->start &&
                resume->prefix->retouched == acc.retouched) {
                resume->outPrefix = resume->prefix;      // untouched: re-share it
            }
            else if (resume->preScratch) {
                /* Snapshot into the caller's spare prefix buffer -- guaranteed not to be
                   the one being served as `prefix` (see StackResume), so writing it
                   cannot disturb anything the cache is still handing out as const. */
                assignReusing(*resume->preScratch, acc);
                resume->outPrefix = resume->preScratch;
            }
            else {
                resume->outPrefix = std::make_shared<const WorkingImage>(acc);
            }
            if (timings) timings->stackCopyMs += sub.restart();
        }

        /* The statistics sample is shared by the proxy, the settle render and the Detail
           patch so that all three draw one curve, so it takes the layer too. The LOCAL
           sample is left to be made from the pixels when it is asked for. */
        std::shared_ptr<StatSampleSlot> layered;
        if (L.pixels) {
            layered = std::make_shared<StatSampleSlot>();
            std::shared_ptr<const WorkingImage> s;
            if (acc.statSlot) {
                std::lock_guard<std::mutex> lock(acc.statSlot->mutex);
                s = acc.statSlot->sample;
            }
            if (s && L.pixelsAt) {
                if (const auto reduced = L.pixelsAt(s->width, s->height, QRect())) {
                    auto with = std::make_shared<WorkingImage>(*s);
                    PixelLayer::blendOver(with->rgb.data(), with->width, with->height,
                                          *reduced, nullptr, L.opacity, tone);
                    s = with;
                }
            }
            layered->sample = s;
        }
        const float *maskAt = masked ? L.mask->data() : nullptr;

        /* A layer with no adjustments: straight over what is below. */
        if (L.pixels && L.params.isIdentity()) {
            const PixelLayer::LookShares look = lookShares(acc);
            PixelLayer::blendOver(acc.rgb.data(), acc.width, acc.height, *L.pixels,
                                  maskAt, L.opacity, tone, L.pixels->beforeLook ? nullptr : &look);
            markLayer(acc, L, maskAt);
            acc.statSlot = layered;
            if (capture) resume->outLayer.reset();
            if (timings) timings->stackBlendMs += sub.restart();
            continue;
        }

        /* Develop this scope from the running ACCUMULATOR (the result of the scopes
           below), so where masks overlap the adjustments COMPOUND rather than the top
           scope replacing the one below -- e.g. two overlapping +1-stop scopes give ~+2
           stops in the overlap. In scene-linear this stacking is the natural per-op
           composition (exposure multiplies, etc.). An identity scope aliases acc (no
           copy/Apply) and blends to a no-op. */
        WorkingImage &layBuf = (resume && resume->layScratch) ? *resume->layScratch
                                                             : layLocal;
        const WorkingImage *layP = &acc;
        std::shared_ptr<const WorkingImage> layShared;   // set only on a resumed layer
        if (!L.params.isIdentity()) {
            /* A mask-only edit leaves this scope's developed pixels untouched, so the
               caller can hand them straight back and the develop pass is skipped -- the
               point of the whole mechanism. */
            if (resumed && i == resume->start && resume->layer && resume->layer->isValid()
                && size_t(resume->layer->width) * size_t(resume->layer->height) == n) {
                layShared = resume->layer;
                layP = layShared.get();
            }
            else {
                assignReusing(layBuf, acc);
                if (L.pixels) {         // its own color, on the photo (PixelLayer::paint)
                    PixelLayer::paint(layBuf.rgb.data(), layBuf.width, layBuf.height,
                                      *L.pixels, tone);
                    layBuf.statSlot = layered;
                }
                if (timings) timings->stackCopyMs += sub.restart();
                Develop::StageTimings stage;
                develop.Apply(layBuf, L.params, timings ? &stage : nullptr);
                if (timings) {
                    timings->stackApplyMs += sub.restart();
                    addStageTimings(*timings, stage);
                }
                layP = &layBuf;
            }
        }
        if (capture) {
            /* An identity scope has no layer of its own -- it aliases the accumulator --
               so hand back nothing and let the next call re-alias. */
            if (layP == &acc)   resume->outLayer.reset();
            else if (layShared) resume->outLayer = layShared;   // resumed: re-share it
            else if (resume->outScratch) {
                /* Snapshot into the caller's spare buffer. It is guaranteed not to be
                   the one being handed back as `layer` (see StackResume), so writing it
                   cannot disturb anything the cache is still serving as const. */
                assignReusing(*resume->outScratch, layBuf);
                resume->outLayer = resume->outScratch;
            }
            else                resume->outLayer =
                                    std::make_shared<const WorkingImage>(layBuf);
            if (timings) timings->stackCopyMs += sub.restart();
        }

        const float *hi = layP->rgb.data();
        float *dst = acc.rgb.data();
        if (L.pixels) {
            const PixelLayer::LookShares look = lookShares(acc);
            PixelLayer::blendEdited(dst, hi, acc.width, acc.height, *L.pixels, maskAt,
                                    L.opacity, tone, L.pixels->beforeLook ? nullptr : &look);
            markLayer(acc, L, maskAt);
            acc.statSlot = layered;
        }
        else if (!masked) {                         // global scope: its params on top of acc
            const float *src = hi;
            maskParallelFor(n, [=](size_t i0, size_t i1) {
                std::copy(src + i0*3, src + i1*3, dst + i0*3);
            });
        }
        else {
            const float *mk = L.mask->data();
            maskParallelFor(n, [=](size_t i0, size_t i1) {
                for (size_t i = i0; i < i1; ++i) {
                    const float m = mk[i];
                    const size_t j = i * 3;
                    if (m <= 0.0f) continue;                       // scope has no effect here
                    if (m >= 1.0f) {                               // fully the scope
                        dst[j+0] = hi[j+0]; dst[j+1] = hi[j+1]; dst[j+2] = hi[j+2];
                        continue;
                    }
                    const float im = 1.0f - m;
                    if (kPerceptualMaskBlend) {                    // B: lerp in perceptual space
                        dst[j+0] = maskDec(maskEnc(dst[j+0])*im + maskEnc(hi[j+0])*m);
                        dst[j+1] = maskDec(maskEnc(dst[j+1])*im + maskEnc(hi[j+1])*m);
                        dst[j+2] = maskDec(maskEnc(dst[j+2])*im + maskEnc(hi[j+2])*m);
                    } else {                                       // A: lerp in scene-linear
                        dst[j+0] = dst[j+0]*im + hi[j+0]*m;
                        dst[j+1] = dst[j+1]*im + hi[j+1]*m;
                        dst[j+2] = dst[j+2]*im + hi[j+2]*m;
                    }
                }
            });
        }
        if (timings) timings->stackBlendMs += sub.restart();

        layShared.reset();
        if (timings) timings->stackFreeMs += sub.restart();
    }

    /* Release the layer buffer ONCE, after every scope has finished with it, rather than
       per scope. Attributed here rather than left to the closing brace so a free that
       does happen is measured instead of landing between stages; with a scratch buffer
       there is nothing to release -- that is the point -- so `free` staying at 0 is the
       probe confirming the scratch is in use. */
    layLocal = WorkingImage();
    if (timings) timings->stackFreeMs += sub.restart();

    if (timings) timings->developMs = t.restart();

    OutputTransform output;
    /* view is from the BASE (scope 0) params: the view transform maps the whole image, so
       a per-scope value would mean different looks in different parts of one picture. */
    const bool ok = depth == OutDepth::Sixteen
                        ? output.ToImage16(acc, out, space, view)
                        : output.ToImage(acc, out, space, view, proof);
    if (timings) timings->toImageMs = t.restart();

    /* Same reason: a locally-allocated accumulator is ~w*h*12 bytes and dies on return,
       inside the caller's wall-clock but outside every stage above. A scratch-backed one
       is kept for the next tick and costs nothing here. */
    accLocal = WorkingImage();
    if (timings) timings->outFreeMs = t.elapsed();
    return ok;
}

WorkingImage WorkingImageCache::downscaled(const WorkingImage &src, int targetLongEdge)
{
    if (!src.isValid() || targetLongEdge <= 0) return src;

    const int longEdge = std::max(src.width, src.height);
    if (longEdge <= targetLongEdge) return src;   // already small enough

    const double f = static_cast<double>(targetLongEdge) / longEdge;
    const int dw = std::max(1, static_cast<int>(src.width  * f + 0.5));
    const int dh = std::max(1, static_cast<int>(src.height * f + 0.5));

    /* INTER_AREA is the correct (anti-aliasing) filter for shrinking. The WorkingImage buffer
       is interleaved float RGB, so it maps directly onto a CV_32FC3 view with no copy. */
    const cv::Mat srcMat(src.height, src.width, CV_32FC3,
                         const_cast<float *>(src.rgb.data()));
    WorkingImage dst;
    dst.width = dw;
    dst.height = dh;
    /* Every non-pixel field, from the one place that lists them (workingimage.h) -- the
       white balance must resolve identically on the proxy, and so must the COLOR SPACE:
       a proxy that loses its space tag renders as raw sensor data. renderScale is set
       below, after this, because the downscale is exactly what changes it. */
    copyMetadata(dst, src);
    /* Carry the downscale into renderScale (compounding, in case a proxy is proxied
       again). Develop::Sharpen is the one op with an absolute pixel radius, so it needs
       to know how far from full resolution this buffer is; everything else derives its
       radius from max(w,h) and is scale-invariant without help. */
    const float achieved = static_cast<float>(std::max(dw, dh)) /
                           static_cast<float>(longEdge);
    dst.renderScale = src.renderScale * achieved;
    /* A crop's place in its frame is in its own pixels, so it shrinks with them. */
    if (src.frameW > 0) {
        dst.frameX = int(src.frameX * f + 0.5);
        dst.frameY = int(src.frameY * f + 0.5);
        dst.frameW = std::max(1, int(src.frameW * f + 0.5));
        dst.frameH = std::max(1, int(src.frameH * f + 0.5));
    }
    dst.rgb.resize(static_cast<size_t>(dw) * static_cast<size_t>(dh) * 3);
    cv::Mat dstMat(dh, dw, CV_32FC3, dst.rgb.data());
    AreaShrink(srcMat, dstMat, cv::Size(dw, dh));   // staged: see areashrink.h
    return dst;
}
