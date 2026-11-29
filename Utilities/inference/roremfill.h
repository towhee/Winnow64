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
    GREYCARD TRIAL M5: Remove, the generative object removal of RORem (Li et al. 2025,
    an SDXL inpainting UNet fine-tuned for removal; CreativeML Open RAIL++-M), as a
    Replace tool beside Object (LaMa). greycard's mixed-precision ONNX export (a 5.1 GB
    fp16 UNet at 512 and 1024, its VAE, the empty prompt's embeddings as files) and its
    LCM LoRA variant. Ported from greycard's remove.rs and remove/start.rs
    (crates/greycard-ai/src, GPL-3.0-or-later).

    THE PIPELINE, for one painted area (FillSpotGeom kind "remove"):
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
      sample   LCM, 4 steps (3 UNet calls: timesteps 759, 499, 259 of 999..259 cut at
               strength 0.99) by default; Euler discrete over 25 (24 calls) at the
               Greycard preference. Noise from the spot's seed (SplitMix64,
               Box-Muller), so a re-render makes the same fill.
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
    peak. The UNet stays loaded (one at a time) once used.

    CACHING. A fill is made once per spot (its paramsJson, the steps) at the size a
    render first asks for, and kept: each later render re-cuts the window from ITS
    pixels, scales the kept fill to it and re-levels it there, so a slider drag moves the
    fill's tone with the picture without running the model. A render that wants more
    detail than the kept fill has (a full-size render after a proxy one) makes it again.
*/
namespace RoremFill {

enum class Steps { Lcm4 = 0, Euler25 = 1 };

/* The trial's thirteen model files (ModelStore::ensure takes them all). */
QVector<ModelStore::Model> models();

/* The trial's model files are on disk and ORT is built in. */
bool isAvailable();

/* The sampler the Greycard preference picks (G::greycard.removeEuler). */
Steps steps();

/* Remove the object under one "remove" spot of img (the developed, oriented, 8-bit
   full frame) in place. cachePath keys the kept fills. False when nothing was changed
   (no model, refused, too large; logged). Runs on a render worker; shows its progress
   through G::popup. Serialized by the caller (g_spotHealMutex). */
bool apply(QImage &img, const FillSpot &spot, const QString &cachePath);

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
