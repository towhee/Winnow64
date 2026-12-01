#ifndef ROREMFILL_H
#define ROREMFILL_H

#include <QImage>
#include <QRect>
#include <QString>
#include <cstdint>
#include <vector>
#include <QVector>
#include "Develop/editstack.h"        // FillSpot
#include "Utilities/modelstore.h"

/*
    Inpaint's Fast and Best engines: the generative object removal of RORem (Li et al.
    2025, an SDXL inpainting UNet fine-tuned for removal; CreativeML Open RAIL++-M),
    beside Patch (LaMa / MI-GAN). greycard's mixed-precision ONNX export (a 5.1 GB fp16
    UNet at 512 and 1024, its VAE, the empty prompt's embeddings as files) and its LCM
    LoRA variant. Ported from greycard's remove.rs and remove/start.rs
    (crates/greycard-ai/src, GPL-3.0-or-later); greycard trial M5 until 2026-11-30,
    when it was folded into Inpaint as greycard's own Fill does it.

    THE PIPELINE, for one painted area (FillSpotGeom kind "object", engine Fast/Best):
      window   the hole's box with half its longer side again for context on every side,
               no more than twice the hole's depth, at least 32 px (fill.rs window);
               taken down to 1024 on its longer side (refused past four times that)
      square   run at the smaller of 512 and 1024 that holds it; the window mirrored out
               to the square, its hole mirrored too
      start    the window with the hole filled smoothly from round it (push-pull), so the
               sampler does not start from the object it is removing
      latents  the VAE encodes the start and the window with its hole blanked to 0, times
               0.13025; the hole to the latent grid, a latent in it when ANY pixel of its
               8x8 block is (a thin stroke is never missed)
      sample   Fast: LCM, 4 steps (3 UNet calls: timesteps 759, 499, 259 of 999..259
               cut at strength 0.99). Best: Euler discrete over 25 (24 calls). Noise
               from the spot's seed (SplitMix64, Box-Muller), so a re-render makes the
               same fill.
      decode   the VAE decodes; cut back to the window
      checks   refused when the answer OUTSIDE the hole strays from the picture by
               more than 0.02 + twice its detail, or (unless the window is flat)
               correlates with it under 0.5 by 8x8 block means -- what an
               out-of-memory run gives
      level    the answer's gain and offset per channel fitted to the picture over a
               24 px ring round the hole, both box-blurred (radius 8) over the known
               pixels; an offset alone unless the ring spans a range; gains past
               0.9..1.1 dropped
      paste    under the hole, with a short feather outward

    NOT PORTED: greycard's seam gains, "evened" middle and chroma "mottle" passes after
    the level match, its regrain, its tiled VAE (Quark does not need it) and its GPU
    (WebGPU) path -- Core ML takes 400 of the UNet's 4,917 nodes and then fails, so this
    runs on the CPU: about 2.6 s a UNet call at 512 on an M1 Ultra, a 17 s load, 20 GB
    peak.

    WHAT STAYS LOADED (greycard's memory tiers, by the machine's memory, in place of a
    hard cutoff): under 15 GiB nothing is kept between fills; under 23 GiB the UNet;
    under 30 GiB the UNet and the VAE decoder; past that all three. Fast and Best use
    different UNets, so a switch loads the other. WINNOW_FILL_RESIDENT=none|unet|
    decoder|all overrides the tier.

    CACHING. A fill is made once per spot (its paramsJson, which carries the engine) at
    the size a render first asks for, and kept, in memory and on disk (fillsDir(), a
    16-bit file per fill keyed by the source file, its size and date, and the spot), so
    a fill survives a relaunch: each later render re-cuts the window from ITS pixels,
    scales the kept fill to it and re-levels it there, so a slider drag moves the fill's
    tone with the picture without running the model. A render that wants more detail
    than the kept fill has (a full-size render after a proxy one) makes it again.
*/
namespace RoremFill {

enum class Steps { Lcm4 = 0, Euler25 = 1 };

/* The thirteen model files Fast and Best share (ModelStore::ensure takes them all). */
QVector<ModelStore::Model> models();

/* ORT is built in: Fast and Best can run here once downloaded. */
bool canRun();
/* canRun() and the model files are on disk. */
bool isAvailable();

/* The sampler an Inpaint engine runs (FillSpotGeom::Fast or Best). */
Steps steps(int engine);

/* The machine's memory in MB (MW::setupPlatform), for what stays loaded. */
void setMachineMemoryMB(quint64 mb);

/* Where the kept fills are written (the cache folder's Fills). */
QString fillsDir();

/* CANCEL (Esc in Develop, MW::cancelRunningInpaint). A run takes seconds (Fast) to a
   minute (Best), so it can be stopped. Every preview render job is stamped with the
   cancel EPOCH current when it was built (DevelopProperties::stackJob, GUI thread);
   cancel() moves the epoch on, which makes every job built before it stale:
     o the run in progress stops at its next step (before each UNet call, and before
       the VAE encode and decode) and nothing is kept;
     o a render built before the cancel and still waiting for the heal lock starts no
       run of its own -- otherwise the very next queued render would begin the fill
       the user just cancelled.
   A stale job's frame is never shown: the caller drops the spot, which re-renders.
   Epoch 0 means "not cancellable" (export, devPreview builds: stackJobFor). */
quint64 epoch();
void cancel();
/* A run is in progress; its source file and spot (the paramsJson names it). */
bool running(QString *cachePath = nullptr, QString *paramsJson = nullptr);
/* On the render thread, after the composite: true when a fill in it was Cancelled
   (and clears it). Such a frame is missing an inpaint its recipe names, so it is
   never kept as a faithful picture of that recipe. */
bool takeCancelled();
/* Pure: was a job stamped jobEpoch cancelled, the epoch now being current. */
bool isStale(quint64 jobEpoch, quint64 current);

enum class Result {
    Filled,      // the object is removed
    Declined,    // nothing changed (no model, refused, too large; logged): use Patch
    Cancelled    // stopped by cancel(), or the job predates one: leave the spot
};

/* Remove the object under one Object spot with a Fast or Best engine from img (the
   developed, oriented, 8-bit full frame) in place. cachePath (the source file) keys
   the kept fills. jobEpoch is the render job's cancel epoch (see cancel()). Runs on a
   render worker; shows its progress through G::popup. Serialized by the caller
   (g_spotHealMutex). */
Result apply(QImage &img, const FillSpot &spot, const QString &cachePath,
             quint64 jobEpoch = 0);

/* Let the held UNet and VAEs go (about 20 GB). */
void release();

/* ---- pure parts, for the unit test ------------------------------------------- */

/* Euler: the timesteps run and their sigmas with a final 0. */
void schedule(int steps, double strength, std::vector<float> &timesteps,
              std::vector<float> &sigmas);
/* LCM: the timesteps run. */
std::vector<int> lcmTimesteps(int steps, double strength);
/* n standard normals from seed (SplitMix64 + Box-Muller cosine). */
std::vector<float> normals(size_t n, uint64_t seed);
/* A size-square hole (1 = in it) to the size/8 latent grid, any-pixel pooling. */
std::vector<float> latentMask(const std::vector<uint8_t> &hole, int size);
/* The hole's box grown for context (fill.rs window); all in frame pixels. */
QRect window(const QRect &holeBox, float depth, int frameW, int frameH);
/* How deep the hole goes: the farthest a hole pixel is from a known one (chamfer). */
float depth(const std::vector<uint8_t> &hole, int w, int h);
/* RGB float (w*h*3, 0..1) with the hole filled from round it by push-pull. */
std::vector<float> prefilled(const std::vector<float> &rgb, const std::vector<uint8_t> &hole,
                             int w, int h);
/* The level match: gain and offset per channel taking decoded to image over the ring. */
struct Level { float gain[3] = {1, 1, 1}; float offset[3] = {0, 0, 0}; };
Level level(const std::vector<float> &image, const std::vector<uint8_t> &hole,
            const std::vector<float> &decoded, int w, int h, int ring, int lowpass);
/* How far decoded strays from image outside the hole; refused when it does. */
bool plausible(const std::vector<float> &image, const std::vector<uint8_t> &hole,
               const std::vector<float> &decoded, int w, int h, QString *why);

} // namespace RoremFill

#endif // ROREMFILL_H
