#ifndef LIGHTVARIANTS_H
#define LIGHTVARIANTS_H

/*
    THE READY-MADE LIGHTING MASKS: what New mask > Lighting offers beside the plain mask.
    Each is a Lighting submask, perhaps limited to a subject or a part of a person, and
    perhaps with some adjustments already set. There is nothing in one that could not be
    made by hand, so all of it can be edited afterwards, and none of it is stored as a
    variant: a sidecar holds ordinary submasks and sliders, and these numbers can be
    retuned without a migration.

    plain Lighting is in the table so the menu is one list, but it is made as any other
    submask is (DevelopProperties::beginMaskTool); the rest by addLightVariant.

    WARMTH is a shift in MIREDS (a million over the Kelvin), not in Kelvin: 1000 K is a
    strong change to a tungsten photo and a faint one to a photo taken in shade, while a
    mired shift looks the same on both. A higher Temp renders warmer, so warmer is fewer
    mireds.
*/

#include <QString>
#include <QVector>
#include <algorithm>
#include <cmath>
#include "Develop/editstack.h"
#include "Develop/lightmask.h"
#include "Develop/modelmask.h"
#include "Develop/whitebalance.h"

namespace LightVariants {

struct Variant {
    const char *id;             // the menu item's; never stored in a recipe
    const char *label;          // the menu's name, and the new mask's
    const char *tip;
    const char *model;          // what the light is limited to (Develop/modelmask.h) ...
    const char *part;           // ... or nullptr: the whole photo
    const char *nothing;        // said, and no mask made, when that is not in the photo
    bool  shadeSide;            // the surfaces the light does NOT reach
    float exposure;             // EV
    float warmer;               // mireds

    /* Does it change the photo as soon as it is made? */
    bool hasLook() const { return exposure != 0.0f || warmer != 0.0f; }
};

inline constexpr const char *kPlain = "plain";

inline const QVector<Variant> &all()
{
    static const QVector<Variant> v = {
        {kPlain, "Lighting",
         "Chooses the surfaces a light would reach. Aim the light by dragging the sun on "
         "the photo, then use Exposure or Temp to light them.",
         nullptr, nullptr, nullptr, false, 0.0f, 0.0f},
        {"subject", "Lighting on Subject",
         "Lights only the main subject and leaves the background as it is.",
         "birefnet", "subject", "No subject was found in this photo, so no mask was made.",
         false, 0.0f, 0.0f},
        {"person", "Lighting on Person",
         "Lights only the people in the photo and leaves everything else as it is.",
         "sam3", "person", "No person was found in this photo, so no mask was made.",
         false, 0.0f, 0.0f},
        {"warm", "Warm Light",
         "Adds a warm light, like a low sun. Exposure and Temp are already set.",
         nullptr, nullptr, nullptr, false, 0.5f, 35.0f},
        {"sculpted", "Sculpted Portrait",
         "Deepens the side of each face that is away from the light, to give it more "
         "shape. Exposure is already set.",
         "sam3", "facial skin", "No face was found in this photo, so no mask was made.",
         true, -0.8f, 0.0f},
    };
    return v;
}

inline const Variant *find(const QString &id)
{
    for (const Variant &v : all())
        if (id == QLatin1String(v.id)) return &v;
    return nullptr;
}

/*
    Where a light should start so that it comes from the side the photo is ALREADY lit
    from: upper left, or upper right when the surfaces turned right are the brighter ones.
    Sculpted Portrait needs it: shading the bright side of a face flattens it.

    cov(x, y), 0..1, says which surfaces to look at and luma(x, y) how much light each
    shows (LINEAR), both at 0..1 of the oriented photo. Evenly lit, or too little to go
    by, is the usual upper left.
*/
template <typename Cov, typename Luma>
double azFromBrighterSide(const LightMask::NormalRef &shapes, Cov cov, Luma luma)
{
    constexpr float kTurned = 0.3f;         // 17 degrees or more to one side
    constexpr int kEnough = 50;             // surfaces to judge a side by
    constexpr double kClearly = 1.11;       // 0.15 EV
    if (!shapes.valid()) return LightMask::kDefaultAz;
    double sum[2] = {0.0, 0.0};
    int count[2] = {0, 0};
    for (int y = 0; y < shapes.h; ++y)
        for (int x = 0; x < shapes.w; ++x) {
            const float *p = &shapes.n[(size_t(y) * shapes.w + x) * 4];
            if (p[3] < 0.5f || std::abs(p[0]) < kTurned) continue;
            const double onx = (x + 0.5) / shapes.w, ony = (y + 0.5) / shapes.h;
            if (cov(onx, ony) < 0.5f) continue;
            const int side = p[0] > 0.0f;
            sum[side] += luma(onx, ony);
            ++count[side];
        }
    if (count[0] < kEnough || count[1] < kEnough) return LightMask::kDefaultAz;
    const bool right = sum[1] / count[1] > kClearly * sum[0] / count[0];
    return right ? LightMask::wrapAz(180.0 - LightMask::kDefaultAz) : LightMask::kDefaultAz;
}

/* Its submasks, the light first: that is the one opened, with the sun on the photo. */
inline QVector<MaskComponent> components(const Variant &v,
                                         double az = LightMask::kDefaultAz)
{
    MaskComponent light;
    light.tool = int(MaskTool::Lighting);
    light.op = int(MaskOp::Add);
    light.inverted = v.shadeSide;
    light.paramsJson = LightMask::defaultParams(az);
    QVector<MaskComponent> out{light};
    if (v.model) {
        MaskComponent part;
        part.tool = int(MaskTool::Model);
        part.op = int(MaskOp::Intersect);
        part.feather = 0.0f;                    // as beginMaskTool: its own edge is right
        part.paramsJson = ModelMask::paramsJson(v.model, v.part);
        out << part;
    }
    return out;
}

/* `kelvin` made warmer by `mireds`, within what the Temp slider holds. */
inline float warmed(float kelvin, float mireds)
{
    const float m = 1.0e6f / std::max(kelvin, 1.0f) - mireds;
    const float k = m > 1.0e6f / WhiteBalance::kMaxKelvin ? 1.0e6f / m
                                                          : WhiteBalance::kMaxKelvin;
    return std::clamp(k, WhiteBalance::kMinKelvin, WhiteBalance::kMaxKelvin);
}

/* Set its adjustments on a new mask. The photo's own Temp and Tint (`asShotK`,
   `asShotTint`) are where the warmth starts from: a mask's Temp is measured from them,
   and is applied on top of whatever Base has done. */
inline void applyLook(const Variant &v, float asShotK, float asShotTint, EditParams &p)
{
    p.exposure = v.exposure;
    if (v.warmer == 0.0f) return;
    p.temp = warmed(asShotK, v.warmer);
    p.tint = asShotTint;                        // written together, as the panel does
    p.wbPreset = int(WhiteBalance::Preset::Custom);
}

/* The models its submasks need, all of them, so the download is asked for once. */
inline QVector<ModelStore::Model> files(const Variant &v)
{
    QVector<ModelStore::Model> need{ModelStore::Model::SurfaceNormals};
    if (v.model) need << ModelMask::files(v.model);
    return need;
}

} // namespace LightVariants

#endif // LIGHTVARIANTS_H
