#ifndef HIGHLIGHTOPPOSED_H
#define HIGHLIGHTOPPOSED_H

#include "ImageFormats/Raw/rawimage.h"
#include <cstddef>
#include <cstdint>
#include <vector>

/*
    "INPAINT OPPOSED" HIGHLIGHT RECONSTRUCTION ON THE MOSAIC, every Bayer decode
    (adopted from greycard trial A2 2026-11-30; notes/Documentation.md 10.1.2).

    Ported from greycard's crates/greycard-core/src/develop/highlights.rs
    (github.com/jessolmstead/greycard @6986f89, Copyright Jess Olmstead), itself a port
    of darktable's src/iop/hlreconstruct/opposed.c and the _calc_refavg of segbased.c
    (darktable 4.0 onwards, copyright the darktable developers; the algorithm by Hanno
    Schwalm with garagecoder and Iain of the G'MIC team). All GPL-3.0-or-later; see
    THIRD_PARTY_NOTICES.md. The method and its constants are theirs.

    THE IDEA. For a clipped photosite, the mean of the two OTHER colors in its 3x3
    neighborhood, averaged in cube-root space (the "opposed" average), is a good estimate
    of what it would have read. A per-channel chrominance offset, measured on unclipped
    photosites just outside the clipped areas (a dilation of about three 3x3 blocks),
    removes the cast plain averaging would leave. A photosite is never lowered; one whose
    whole 3x3 neighborhood is clipped has nothing to rebuild from and goes to neutral at
    the brightest channel's clip (greycard's departure from darktable, which leaves that
    to its tone mapper).

    WHERE IT RUNS, AND WHAT IT REPLACES. On the black-subtracted mosaic, after PMRID and
    before the demosaic (RawFormat::Decode), in place of RawColor::ReconstructHighlights
    after it: with the trial on, the post-demosaic rebuild is skipped, because every
    photosite filled here sits above its 0.97 threshold and would be rebuilt again.
    Filling the mosaic first also means AHD never interpolates across a flat clipped
    plateau, the source of the dotted magenta lines that set that 0.97.

    WHITE BALANCE AND CLIP. The arithmetic is on white-balanced values (the decode's own
    as-shot multipliers, RawColor::Characterise), read as cfa * wb[c] / white and written
    back divided out, so nothing else in the decode changes. Channel c is clipped at
    wb[c] x level[c] x kClipMagic, where level[c] is 1 (the declared white) unless the
    channel piles up lower -- a camera that saturates below its white (MeasureLevels, the
    mosaic twin of RawColor's MeasureClip).

    HEADROOM. Filled values can exceed white (a clipped green rebuilt from red and blue
    reads up to max(wb) x white). They are stored in the uint16 mosaic; a 14-bit raw has
    4x headroom there. When a fill would pass 65535 (a 16-bit white), the whole mosaic
    and its white are scaled down together first, so the demosaic's 1/white still gives
    the same values, at the cost of a fraction of one bit.

    Bayer only: X-Trans and Linear Raw return -1 and keep the shipping rebuild.
*/
namespace HighlightOpposed {

constexpr float  kClipMagic = 0.987f;   // this close to the clip counts as clipped
constexpr float  kLowClip   = 0.2f;     // darker than this share of clip does not vote
constexpr size_t kMinVotes  = 100;      // fewer votes and the offset stays zero

struct Stats {
    size_t clipped = 0;                 // photosites at or over their clip
    float  chrominance[3] = {0, 0, 0};  // offset added to the opposed average
    size_t votes[3] = {0, 0, 0};        // unclipped photosites near clipped that voted
    float  scale = 1.0f;                // mosaic scale applied for headroom (Apply)
    float  level[3] = {1, 1, 1};        // saturation per channel, share of white (Apply)
};

/* One rebuilt photosite: its index and its new WHITE-BALANCED, white-normalised value. */
struct Site {
    size_t index;
    float  value;
};

/*
    The core, on a uint16 mosaic read as cfa[i] * k[color] (k = wb / white): every
    photosite at or over its clip and the value it takes, in index order. colors is the
    2x2 color table indexed ((y & 1) << 1) | (x & 1), 0 R 1 G 2 B. Empty when nothing is
    clipped.
*/
std::vector<Site> Sites(const uint16_t *cfa, int W, int H, const int colors[4],
                        const float k[3], const float clips[3], Stats &stats);

/* The 2x2 color table of a Bayer pattern; false for anything else. */
bool BayerColors(CfaPattern pattern, int colors[4]);

/*
    Per-channel saturation level in white-normalised units: the channel's maximum when
    a pile-up sits there (at least max(64, n / 100000) photosites within 0.5% of it,
    and the maximum at least 0.5), else 1. Never above 1.
*/
void MeasureLevels(const RawImage &raw, float level[3]);

/*
    The trial on a black-subtracted Bayer RawImage, in place, with the decode's as-shot
    white balance wb (green 1). Returns the number of photosites rebuilt (0 when nothing
    clipped), or -1 when it does not apply (not Bayer, invalid white balance) -- then the
    caller keeps ReconstructHighlights.

    ceiling > 0 caps every rebuilt value there, in white-balanced units: greycard's
    classical fill (opposed, then a cut at the brightest channel's clip), which is what
    the learned fill (highlightfill.h) was trained on. 0, the default, leaves the
    fills uncapped for the fade.
*/
int Apply(RawImage &raw, const float wb[3], Stats *stats = nullptr, float ceiling = 0.0f);

/*
    THE FADE, after the demosaic. Opposed alone turns bright whites PINK where two
    channels clipped: each is rebuilt from the one real channel and the other clipped
    one, so the highest-gain unclipped channel (red) wins. darktable and greycard leave
    that to their tone mappers; Winnow's own rebuild fades such pixels to neutral, and
    this is that fade, ported from HighlightRecon (LightCraft, MIT; see its header):
    per pixel, how far the rebuilt channels lie above their clip against how far the
    lowest unclipped channel still lies below its own, in stops. A pale pixel's color
    goes over from the start, a strongly colored one's (or one whose own color is still
    measured: one channel clipped, the next well below) only in the second half; the
    brightness goes over to the brightest plausible neutral in the second half. A
    pixel with one channel just clipped is barely touched, so opposed's color stands
    where it is real.

    rgb is the demosaiced camera RGB (white-normalised, before white balance), wb the
    as-shot multipliers, level the Stats::level Apply measured. skip, when given, marks
    pixels to leave alone, one bit each, skipStride 64-bit words a row (the learned
    fill's HighlightFill::Changes). Returns the pixels it changed.
*/
int Fade(float *rgb, int w, int h, const float wb[3], const float level[3],
         const uint64_t *skip = nullptr, int skipStride = 0);

} // namespace HighlightOpposed

#endif // HIGHLIGHTOPPOSED_H
