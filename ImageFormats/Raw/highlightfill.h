#ifndef HIGHLIGHTFILL_H
#define HIGHLIGHTFILL_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct RawImage;

/*
    THE LEARNED HIGHLIGHT FILL (hl-1, and hl-2's size gate, unused), after the opposed
    rebuild on every Bayer decode (adopted from greycard trial A2 2026-11-30; notes/
    Documentation.md 10.1.2).

    Ported from greycard's crates/greycard-core/src/develop/highlight_fill/ and its
    reference, scripts/highlight-fill-oracle/ (oracle.py, SPEC.md), with the trained
    weights hl-1.bin from crates/greycard-ai/src/highlight/ (github.com/jessolmstead/
    greycard @6986f89, Copyright Jess Olmstead, GPL-3.0-or-later; the weights were
    trained on the author's own photographs). See THIRD_PARTY_NOTICES.md. The method, its
    constants and the order of every step are greycard's; SPEC.md's stage numbers are
    used below.

    WHAT IT DOES. Opposed rebuilds each clipped photosite from its neighbors, which is
    right at the edge of a clipped area and flat further in: a blown lamp or sun reads as
    a plateau at the clip, and a blown sky's hue stops at its rim. The fill finds each
    clipped region on a half-size grid and reads twenty numbers about it (its size and
    depth, the brightness and color of its unclipped rim and of its partly clipped band,
    the channel clips), plus a context vector a small convolutional encoder makes from a
    384 px thumbnail of the whole frame. A 128-wide MLP turns those into twelve
    parameters per region, and a fixed synthesis (blurred depth fields, a harmonic
    continuation of the rim's color, a core-to-band hand-over) turns the parameters into
    two half-size fields: a gain in stops and an Oklab a/b offset. The fields are
    upsampled and applied in Oklab at the clipped pixels only. Every other pixel keeps
    its bits.

    INPUT. Linear Rec.2020 over the ceiling: x = M.rgb / ceiling, where M is the decode's
    camera->working matrix with the as-shot white balance folded in
    (CameraColor::camToWorking . diag(asShotMul)), and the ceiling is the brightest
    channel's clip. That is what greycard feeds it from its own develop
    (highlight_fill/camera.rs). The fields come back through M^-1, so the base stays
    camera-native. The codes are read on the mosaic BEFORE opposed rewrites it
    (MosaicCodes): for each 2x2 Bayer cell, how many of its colors have a clipped
    photosite.

    VERSIONS. hl-1 (Hl1()) is what greycard's editor runs. hl-2 (Hl2()) is hl-1 with a
    size gate: the network never saw a region deeper than about 192 px, so regions deeper
    than 168 to 224 px (smoothstep), and their neighbors within 96 px, keep the classical
    fill. hl-2's optional core ramp is not ported; hl-2 itself does not use it.

    PRECISION. Plain float loops, as greycard, so each output is summed in one fixed
    order and the result does not depend on the thread count. tests/unit/
    tst_highlightfill.cpp checks every stage against the oracle's fixtures within SPEC's
    tolerances.
*/
namespace HighlightFill {

constexpr int kFeatures = 20;           // region features the MLP reads
constexpr int kContext = 32;            // the encoder map's channels
constexpr int kHidden = 128;            // the MLP's hidden width
constexpr int kOutputs = 12;            // numbers per region (r0..r11)
constexpr int kThumbChannels = 5;       // log2 r g b, any- and all-clipped shares
constexpr int kParameters = 57964;      // every weight and bias
constexpr int kThumbLong = 384;         // the thumbnail's long edge
constexpr int kTile = 16;               // the fields' tile, half-size cells a side

/* hl-2's size gate. Lengths in full-size px at look scale 1. */
struct Reach {
    double gate[2] = {168.0, 224.0};    // whole up to gate[0], none from gate[1]
    double near = 96.0;                 // a region takes its neighbors' smallest gate
};

/* A version's look constants, fixed beside its weights (oracle.py's constants block). */
struct Look {
    double coreWhiten = 0.5;
    double coreBoost = 1.4;
    double harmonicBright = 0.25;
    double depthTie[2] = {12.0, 48.0};
    double gainSigma = 6.0;
    bool hasReach = false;
    Reach reach;
};
Look Hl1();
Look Hl2();

/* The network's weights: five 3x3 convolutions and three linears. */
struct Weights {
    struct Layer {
        std::vector<float> weight, bias;
    };
    Layer encoder[5];
    Layer mlp[3];

    /* greycard's single-blob format ("GCHLFILL", version 1, the tensors in state-dict
       order, little-endian). Refuses anything else, as greycard's reader does. */
    static bool FromBlob(const unsigned char *bytes, size_t n, Weights &out,
                         std::string *err = nullptr);
    /* The sixteen tensors in state-dict order, each its expected length. */
    static bool FromTensors(std::vector<std::vector<float>> tensors, Weights &out,
                            std::string *err = nullptr);
    size_t Parameters() const;
};

/* The state-dict tensor names, in blob order (the fixtures' file names). */
extern const char *const kTensorNames[16];

/* The built-in hl-1 weights (resource :/highlightfill/hl-1.bin), parsed once on first
   use. Null when the resource is missing or refused. */
const Weights *BuiltIn();

/*
    The clip codes: per CFA cell, the count (0..3) of colors with a clipped photosite.
    cell 1 holds one code per pixel (the fixtures); cell 2 one per 2x2 Bayer cell laid
    from the mosaic's origin. Only the low 7 bits count (bit 7 is untrusted).
*/
struct Codes {
    int width = 0, height = 0;          // the picture the codes cover
    int cell = 1;
    int cellsWide = 0;
    std::vector<uint8_t> data;
    uint8_t at(int x, int y) const {
        return data[static_cast<size_t>(y / cell) * cellsWide + x / cell] & 0x7F;
    }
    bool empty() const { return data.empty(); }
};

/*
    A black-subtracted Bayer mosaic's codes. A photosite is clipped where opposed takes
    it as clipped: at or over level[c] x white x kClipMagic (HighlightOpposed, so the
    codes and what opposed rebuilds agree to the photosite). Empty when not Bayer or
    nothing clipped; *anyClipped says which (optional).
*/
Codes MosaicCodes(const RawImage &raw, const float level[3], bool *anyClipped = nullptr);

/* The fill's input as it reads it: rgb as is, or, through, m.rgb / scale. */
struct Source {
    const float *rgb = nullptr;
    int width = 0, height = 0;
    bool through = false;
    float m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    float scale = 1.0f;
    std::array<float, 3> at(int x, int y) const {
        const float *p = rgb + (static_cast<size_t>(y) * width + x) * 3;
        if (!through) return {p[0], p[1], p[2]};
        std::array<float, 3> o;
        for (int c = 0; c < 3; ++c)
            o[c] = (m[c][0] * p[0] + m[c][1] * p[1] + m[c][2] * p[2]) / scale;
        return o;
    }
};

/* ---- The stages, exposed for tests/unit/tst_highlightfill.cpp. ---- */

/* A half-size cell's flags (SPEC stage 1): fa = three or four of its pixels have a
   clipped channel; fc = three or four are fully clipped (and fa); kh = the largest
   code. */
struct Cell {
    uint8_t v = 0;
    bool fa() const { return v & 4; }
    bool fc() const { return v & 8; }
    int kh() const { return v & 3; }
};

/* One row of the region table (SPEC stage 9). Row 0 is the outside when any cell is
   outside every region. */
struct Region {
    uint32_t id = 0;
    uint64_t area = 0;
    float depth0 = 0;
    float ybr = 0; uint64_t cbr = 0;
    float yb1 = 0; uint64_t cb1 = 0;
    float yb2 = 0; uint64_t cb2 = 0;
    uint64_t ccore = 0;
    float ar = 0, br = 0;
    float an = 0, bn = 0; uint64_t cbn = 0;
    float thin = 0;
    float centroid[2] = {0, 0};
    std::array<float, kFeatures> Features(const float clips[3]) const;
};

/* The harmonic continuation at a quarter of the half grid (SPEC stage 6). */
struct Harmonic {
    int width = 0, height = 0;
    std::vector<uint8_t> known;
    std::vector<std::array<float, 2>> val, cur;
    std::array<float, 2> At(int x, int y, int wh, int hh) const;
};

/* Everything the synthesis reads besides the network (SPEC stages 1-6 and 9). */
struct Analysis {
    int width = 0, height = 0, halfWidth = 0, halfHeight = 0;
    std::vector<Cell> cells;
    std::vector<std::array<float, 2>> abh;
    std::vector<uint32_t> inv;          // each cell's row in regions
    std::vector<uint32_t> ids;          // each row's id (0: the outside)
    std::vector<uint16_t> d0, dc0;      // px to the nearest cell not fa / not fc
    Harmonic harmonic;
    std::vector<Region> regions;
    std::vector<std::array<float, kFeatures>> features;
    std::vector<std::array<float, 2>> grid;
    /* Kept for the tests only when asked (Analyze's keepTrace). */
    std::vector<uint32_t> ring;
    std::vector<float> yh;
};

/* SPEC stages 1-6 and 9's features. nullopt when no cell is fa, or (gateHi > 0, hl-2)
   when every region is at least gateHi px deep. */
std::optional<Analysis> Analyze(const Source &x, const Codes &codes, const float clips[3],
                                float harmonicBright, float gateHi = -1.0f,
                                bool keepTrace = false);

/* SPEC stage 7: box means to a long edge of longEdge, channels last. */
struct Thumbnail {
    int width = 0, height = 0;
    std::vector<float> data;
};
Thumbnail MakeThumbnail(const Source &x, const Codes &codes, int longEdge = kThumbLong);

/* SPEC stage 8: the encoder's map, channels first. */
struct ContextMap {
    int height = 0, width = 0;
    std::vector<float> data;
    std::array<float, kContext> Sample(float gx, float gy) const;
};
ContextMap Encode(const Weights &w, const float *thumb, int height, int width);

/* SPEC stage 9: one region's outputs, and every row's (the outside's zeroed). */
std::array<float, kOutputs> Outputs(const Weights &w, const float *features,
                                    const float *context);
std::vector<std::array<float, kOutputs>> RegionOutputs(const Analysis &a,
                                                       const ContextMap &map,
                                                       const Weights &w);

/* SPEC stage 10's per-region parameters from r0..r11. */
struct Params {
    float h = 0, l = 0, beta = 0, gamma = 0, kappa = 0, c[2] = {0, 0};
    float betaB = 0, gammaR = 0, kappaR = 0, h2 = 0, l2 = 0;
    static Params Make(const std::array<float, kOutputs> &r, float depth, float cdepth);
};

/* The two half-size fields (gain in stops, Oklab a and b), kept by 16x16 tile; a tile
   never written reads 0. */
class Fields {
public:
    Fields() = default;
    Fields(int width, int height, int halfWidth, int halfHeight);
    std::array<float, 3> Value(int cx, int cy) const;
    void Merge(int tx, int ty, const std::vector<std::array<float, 3>> &tile);
    /* The fields at picture pixel (x, y), bilinear x2 (SPEC stage 11). */
    std::array<float, 3> Upsampled(int x, int y) const;
    bool Empty() const { return data.empty(); }
    int Width() const { return width; }
    int Height() const { return height; }
    size_t Tiles() const { return data.size() / (kTile * kTile); }
private:
    int width = 0, height = 0, halfWidth = 0, halfHeight = 0, tilesWide = 0;
    std::vector<uint32_t> index;
    std::vector<std::array<float, 3>> data;
};

/* Per row of the region table, what the synthesis settled (the tests read these). */
struct SynthesisTrace {
    std::vector<float> depth, cdepth;
    std::vector<Params> params;
};

/* SPEC stage 10 at look scale f (1 at full size). */
Fields Synthesize(const Analysis &a, const std::vector<std::array<float, kOutputs>> &outputs,
                  const Look &look, double f, SynthesisTrace *trace = nullptr);

/* SPEC stage 11's per-pixel fill in the fill's units: false where it leaves x as is. */
bool FillPixel(const float x[3], float gain, const float dab[2], float out[3]);

/* ---- The whole fill. ---- */

/* SPEC stages 1-10: the fields, or nullopt when nothing is clipped enough to fill. */
std::optional<Fields> MakeFields(const Source &x, const Codes &codes, const float clips[3],
                                 const Weights &w, const Look &look, double f);

/* Which pixels a fill changed: per row, ceil(width / 64) words. */
struct Changes {
    int width = 0, height = 0, stride = 0;
    std::vector<uint64_t> bits;
    bool Has(int x, int y) const {
        return (bits[static_cast<size_t>(y) * stride + x / 64] >> (x % 64)) & 1u;
    }
};

/* The fill on a picture already in its units (x in place), as the fixtures run it.
   Returns the pixels changed. */
int FillPlain(float *x, int width, int height, const Codes &codes, const float clips[3],
              const Weights &w, const Look &look, double f);

struct Stats {
    int regions = 0;                    // regions in the table (outside row excluded)
    int changed = 0;                    // pixels the fill changed
    size_t tiles = 0;                   // field tiles written
    double ms = 0;                      // time taken
};

/*
    The fill on the decode's camera-native picture, in place (RawFormat::Decode):
    toWorking is camToWorking . diag(asShotMul), ceiling the brightest channel's clip in
    white-balanced units, clips each channel's clip over it. Returns the pixels changed
    (0 when nothing was clipped enough), or -1 when it could not run (no weights, a
    singular matrix, codes of another size). changes, when given, records which.
*/
int FillCamera(float *rgb, int width, int height, const Codes &codes,
               const float clips[3], const float toWorking[3][3], float ceiling,
               const Weights &w, const Look &look, double f, Changes *changes = nullptr,
               Stats *stats = nullptr);

} // namespace HighlightFill

#endif // HIGHLIGHTFILL_H
