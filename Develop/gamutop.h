#ifndef GAMUTOP_H
#define GAMUTOP_H

#include "Develop/colorspace.h"

/*
    THE GAMUT OP -- how every render's output stage brings a color into the output
    (OutputTransform::ToImage / ToImage16, GamutOpFor).

    Ported from greycard's crates/greycard-render/src/gamut.rs (github.com/jessolmstead/
    greycard @6986f89, Copyright Jess Olmstead, GPL-3.0-or-later; see
    THIRD_PARTY_NOTICES.md). greycard writes it from the published math of Björn
    Ottosson's gamut clipping (2021) and ACES 1.3's Reference Gamut Compression; this is
    a line-for-line port of greycard's arithmetic, not of either of those.

    What it replaces. Winnow's output stage finishes a display-referred working-space
    color with HighlightRolloff (a channel over white bleeds into the other two) or, for
    a picture already rendered for a display, DisplayGamutClip; a channel UNDER zero (a
    color outside the output gamut) is then clamped per channel, which turns its hue.
    The op instead takes the color into the output as three composed parts, each the
    identity under its own threshold:

      1. THE RAIL. Each channel's rise over the color's luminance, as a share of the
         headroom to white, is rolled toward white past a knee (in sRGB's primaries for a
         scene, so every output shows the same lights; in the output's own for a display
         picture). A channel under zero takes the least scale any channel got.
      2. THE BOUND. A color further out than bound[0] of the output's edge has its reach
         rolled toward bound[1], moving its negative channels toward a soft clamp.
      3. THE ROLL. Chroma at held Oklab hue and lightness: the identity to roll[0] of the
         edge, reaching the edge at roll[1] (ACES' power curve, power 1.2).

    The edge is found along the Oklab ray from the grey axis at the color's lightness out
    through the color: along it each output channel is a cubic in the share of chroma,
    and a fixed 20 halvings find where the ray's depth past the faces meets a spring to
    the chord (the straight line from grey through the color). See reachAlong().

    Thresholds: Scene() for a raw's scene, the only one Winnow renders with. Edge()
    (thresholds of one: nothing inside the output moves) is the original's choice for a
    picture already rendered for a display; Winnow keeps DisplayGamutClip there, fitted
    to Lightroom (OutputTransform, GamutOpFor), so Edge() lives on for the port's tests.

    Most pixels never reach the Oklab maths: a color inside the output whose smallest
    channel keeps 15% of its brightest, and under the rail's knee, returns after one
    matrix (the early out, which is the same to the bit as the full solve).

    NOT PORTED: greycard's "floor" (a pre-curve whitening of far-out lights) -- it is
    tuned to greycard's own per-channel display curve, which Winnow does not have.
*/
namespace GamutOp {

struct M3 { float m[3][3]; };

struct Params {
    bool  rail = true;   float railKnee = 0.9f,  railLimit = 2.4f;
    bool  bound = true;  float boundOnset = 1.1f, boundLimit = 1.2f;
    float rollKnee = 0.85f, rollLimit = 1.6f;
    float soft = 0.01f;         // the bound's soft clamp, share of the brightest channel
    bool  ownTop = false;       // rail in the output's primaries, not sRGB's

    static Params Scene() { return Params{}; }
    static Params Edge() {
        Params p;
        p.railKnee = 1.0f; p.railLimit = 2.4f;
        p.bound = false;
        p.rollKnee = 1.0f; p.rollLimit = 1.0f;
        p.soft = 0.0f;
        p.ownTop = true;
        return p;
    }
    /* The reach under which neither the bound nor the roll acts. */
    float Onset() const;
};

constexpr float kPower  = 1.2f;     // the roll's and the bound's power, ACES' own
constexpr float kSpring = 0.1f;     // the edge's spring to the chord
constexpr int   kBisect = 20;       // halvings that find the edge
constexpr float kEarly  = 0.15f;    // smallest/brightest share that skips the op

float RollAt(float r, float knee, float limit);
float BoundAt(float r, float a, float b);

class Op {
public:
    /* For the output reached from `working` by toOut (rows). False when a matrix does
       not invert, or `working` is CameraNative (no fixed primaries). An output as wide as
       the working space takes thresholds of one past the rail, as greycard does. */
    bool Init(const M3 &toOut, ColorSpaceMath::ColorSpace working, const Params &p);

    /* A working-space color into the output, linear, inside its cube. */
    void Apply(const float c[3], float out[3]) const;
    /* Apply before the final clamp; early = false runs the full solve (tests). */
    void Unclamped(const float c[3], float out[3], bool early = true) const;

    /* The rail alone on a working-space color: true when a channel moved. */
    bool Rail(float c[3]) const;
    /* Oklab of a working-space color (cone responses under zero held at zero). */
    void Lab(const float c[3], float lab[3]) const;
    /* Chroma over the edge's along the color's ray (0 nearer the axis than onset). */
    float Reach(const float c[3]) const;

    const Params &params() const { return p; }

private:
    struct Ray { float p[4][3]; void At(float t, float o[3]) const; };
    void MakeRay(const float lab[3], Ray &r) const;
    float ReachAlong(const Ray &ray, const float lab[3]) const;
    float EarlyShare() const;

    M3 toSrgb{}, fromSrgb{}, toOut{}, fromOut{}, toLms{}, lmsToOut{};
    float luma[3] = {0, 0, 0};
    Params p;
    float railScale = 0.0f, rollScale = 0.0f;
};

} // namespace GamutOp

#endif // GAMUTOP_H
