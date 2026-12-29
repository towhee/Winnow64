#ifndef LIGHTMASK_H
#define LIGHTMASK_H

/*
    Lighting mask (MaskTool::Lighting): the surfaces an imaginary light would reach. The
    submask selects by which way each surface FACES, so the scope's own adjustments act as
    the light; no pixels are generated.

    THE SHAPES are a map of surface normals (NormalRef), found once per photo by
    Utilities/normalpredictor and registered here by path. The render (buildMaskBuffer)
    and the loupe overlay sample it through coverage(), so the preview is the render.

    AXES, for normals and light alike: x right, y DOWN, z toward the camera, in the
    oriented photo the user sees.

    THE LIGHT is directional, like the sun: the same direction everywhere.

    paramsJson (a published format; every key has a default):
        az       -180..180, where the light comes from round the photo: 0 = the right,
                 90 = below, 180 = the left, -90 = above (y down, so clockwise is
                 positive, and turning the photo adds the turn: Develop/editrotate.h)
        el       -90..90, its height toward the camera: 90 = from the camera, 0 = from
                 the side, below 0 = from behind (rim light)
        spread   0..100, how far round a surface the light reaches
        ambient  0..100, light that reaches every surface whatever way it faces
        shadows  0..100, how dark the shadows one thing casts on another are; 0 = none
        reach    0..100, how deep into the photo the light goes: 100 = everywhere, 0 =
                 only the closest things
    Feather, Edge and Invert are the MaskComponent's own.

    THE FALLOFF runs on s = dot(normal, light): 1 facing the light, 0 side-on, -1 facing
    away. Spread sets where the light is half gone and Feather how gradually it goes.
    Spread 50 with Feather 50 fades from full where a surface faces the light to nothing
    just past side-on, as daylight does. A surface facing the light is always fully lit.

    Shadows take away direct light and leave Ambient; Reach takes both, so what is out
    of reach does not change at all. Both need distances: Develop/lightshadow.h.

    Where there is no surface (sky), coverage is 0 even with Ambient. Invert flips the
    result as it does for every mask, so an inverted Lighting mask does select the sky.

    Header-only, Qt Core only.
*/

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QString>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>
#include "Develop/aimaskprobe.h"

namespace LightMask {

constexpr double kDefaultAz      = -135.0;      // upper left
constexpr double kDefaultEl      = 45.0;
constexpr double kDefaultSpread  = 50.0;
constexpr double kDefaultAmbient = 0.0;
constexpr double kDefaultShadows = 0.0;
constexpr double kDefaultReach   = 100.0;

/* ---- The shapes ---- */

struct NormalRef {
    std::vector<float> n;       // x, y, z, valid (0..1: is there a surface), row-major
    int w = 0, h = 0;
    int degrees = 0;            // the output orientation it was built in (see fits)
    /* Distances, filled in by LightShadow::prepare. Empty = none, and there are then no
       shadows and Reach does nothing. */
    std::vector<float> deep;    // w x h: 0 = the closest things in it, 1 = farthest
    std::vector<float> surface, caster;     // sw x sh: distances to receive, to cast with
    int sw = 0, sh = 0;
    float focal = 1;            // in long edges
    bool hasDistances() const
    { return !deep.empty() && !surface.empty() && surface.size() == caster.size(); }
    bool valid() const
    { return w > 0 && h > 0 && n.size() == size_t(w) * size_t(h) * 4; }
    /* A normal must TURN with the photo, not only move, and the map is stored in the
       oriented frame: one built in another orientation is wrong, not merely misplaced. */
    bool fits(int deg) const { return valid() && degrees == deg; }
    /* How much of the photo has a surface for light to fall on, 0..1, and is it any? */
    double surfaceShare() const
    {
        size_t count = 0;
        for (size_t k = 3; k < n.size(); k += 4) if (n[k] > 0.5f) ++count;
        return valid() ? double(count) / (double(w) * h) : 0.0;
    }
    bool hasSurface() const { return surfaceShare() >= 0.001; }
};

/* How much of one light gets past what is in its way: 1 = all (LightShadow::cast). */
struct ShadowMap {
    std::vector<float> lit;
    int w = 0, h = 0;
};

inline QMutex &refMutex() { static QMutex m; return m; }
inline QHash<QString, std::shared_ptr<const NormalRef>> &refStore()
{ static QHash<QString, std::shared_ptr<const NormalRef>> s; return s; }

/* A full store is emptied, but for onScreen: with many photos selected their previews are
   built one after another, and the photo being worked on must not lose its shapes. */
inline void putRef(const QString &path, std::shared_ptr<const NormalRef> r,
                   const QString &onScreen = QString())
{
    QMutexLocker lk(&refMutex());
    if (refStore().size() > 8) {
        refStore().removeIf([&onScreen](const auto &it) { return it.key() != onScreen; });
        AiMaskProbe::note("shape store: size cap hit, other refs cleared before " + path);
    }
    refStore().insert(path, std::move(r));
}

inline std::shared_ptr<const NormalRef> getRef(const QString &path)
{
    QMutexLocker lk(&refMutex());
    auto it = refStore().find(path);
    return it != refStore().end() ? it.value() : nullptr;
}

struct Sample { float x = 0, y = 0, z = 1, valid = 0; };

/* Bilinear at output-normalized (onx,ony), back to unit length. Each corner counts by how
   sure its surface is, so the sky's meaningless normals do not bend an outline's. */
inline Sample sample(const NormalRef &ref, double onx, double ony)
{
    const double fx = std::clamp(onx, 0.0, 1.0) * (ref.w - 1);
    const double fy = std::clamp(ony, 0.0, 1.0) * (ref.h - 1);
    const int x0 = int(fx), y0 = int(fy);
    const int x1 = std::min(x0 + 1, ref.w - 1), y1 = std::min(y0 + 1, ref.h - 1);
    const float tx = float(fx - x0), ty = float(fy - y0);
    const float *c[4] = {&ref.n[(size_t(y0) * ref.w + x0) * 4],
                         &ref.n[(size_t(y0) * ref.w + x1) * 4],
                         &ref.n[(size_t(y1) * ref.w + x0) * 4],
                         &ref.n[(size_t(y1) * ref.w + x1) * 4]};
    const float k[4] = {(1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty};
    float x = 0, y = 0, z = 0;
    Sample s;
    for (int i = 0; i < 4; ++i) {
        const float weight = k[i] * (c[i][3] + 1e-4f);
        x += weight * c[i][0];
        y += weight * c[i][1];
        z += weight * c[i][2];
        s.valid += k[i] * c[i][3];
    }
    const float len = std::sqrt(x * x + y * y + z * z);
    if (len > 1e-9f) { s.x = x / len; s.y = y / len; s.z = z / len; }
    return s;
}

/* One value per pixel, bilinear, as sample() places it. */
inline float sampleMap(const std::vector<float> &m, int w, int h, double onx, double ony)
{
    const double fx = std::clamp(onx, 0.0, 1.0) * (w - 1);
    const double fy = std::clamp(ony, 0.0, 1.0) * (h - 1);
    const int x0 = int(fx), y0 = int(fy);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float tx = float(fx - x0), ty = float(fy - y0);
    const float *a = &m[size_t(y0) * w], *b = &m[size_t(y1) * w];
    const float top = a[x0] + (a[x1] - a[x0]) * tx, low = b[x0] + (b[x1] - b[x0]) * tx;
    return top + (low - top) * ty;
}

/* ---- The light ---- */

struct Light {
    float x = 0, y = 0, z = 1;      // unit vector TOWARD the light
    float dark = 0, full = 1;       // s at which the light is gone / complete
    float ambient = 0;              // 0..1
    float shadows = 0;              // 0..1
    float reach = 1;                // 0..1, 1 = everywhere

    /* How much of the light a surface facing (nx,ny,nz) gets, 0..1, without Ambient. */
    float direct(float nx, float ny, float nz) const
    {
        const float s = nx * x + ny * y + nz * z;
        if (full - dark < 1e-4f) return s >= full ? 1.0f : 0.0f;    // Feather 0
        const float t = std::clamp((s - dark) / (full - dark), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    /* How much of it gets as deep as NormalRef::deep says, 0..1. */
    float carries(float deep) const
    {
        const float t = std::clamp((reach + kReachFade - deep) / kReachFade, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    static constexpr float kReachFade = 0.3f;
};

inline Light make(double az, double el, double spread, double ambient, double feather,
                  double shadows = kDefaultShadows, double reach = kDefaultReach)
{
    constexpr double rad = 3.14159265358979323846 / 180.0;
    const double a = az * rad, e = std::clamp(el, -90.0, 90.0) * rad;
    Light l;
    l.x = float(std::cos(e) * std::cos(a));
    l.y = float(std::cos(e) * std::sin(a));
    l.z = float(std::sin(e));
    l.ambient = float(std::clamp(ambient, 0.0, 100.0) / 100.0);
    l.shadows = float(std::clamp(shadows, 0.0, 100.0) / 100.0);
    l.reach   = float(std::clamp(reach, 0.0, 100.0) / 100.0);
    /* Half gone at 10 degrees from the light (Spread 0) to 117 (100); 63 at 50. */
    const double half = std::cos((10.0 + std::clamp(spread, 0.0, 100.0) * 1.066) * rad);
    const double soft = 1.1 * std::clamp(feather, 0.0, 100.0) / 100.0;
    l.dark = float(half - soft);
    l.full = float(std::min(1.0, half + soft));     // facing the light is always full
    return l;
}

inline Light fromJson(const QString &paramsJson, double feather)
{
    const QJsonObject o = QJsonDocument::fromJson(paramsJson.toUtf8()).object();
    return make(o.value("az").toDouble(kDefaultAz), o.value("el").toDouble(kDefaultEl),
                o.value("spread").toDouble(kDefaultSpread),
                o.value("ambient").toDouble(kDefaultAmbient), feather,
                o.value("shadows").toDouble(kDefaultShadows),
                o.value("reach").toDouble(kDefaultReach));
}

inline QString defaultParams(double az = kDefaultAz)
{
    QJsonObject o;
    o["az"] = az;
    o["el"] = kDefaultEl;
    o["spread"] = kDefaultSpread;
    o["ambient"] = kDefaultAmbient;
    o["shadows"] = kDefaultShadows;
    o["reach"] = kDefaultReach;
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

/* An angle brought into -180..180, as az is stored. */
inline double wrapAz(double az)
{
    az = std::fmod(az, 360.0);
    if (az > 180.0) az -= 360.0;
    if (az <= -180.0) az += 360.0;
    return az;
}

/* `az` as the panel's Direction, 0 = above and clockwise, and back. */
inline double directionOf(double az)    { return wrapAz(az + 90.0); }
inline double azOf(double direction)    { return wrapAz(direction - 90.0); }

/* `cast`: this light's shadows, LightShadow::mapFor(ref, light), or null for none. */
inline float coverage(const NormalRef &ref, const Light &light, double onx, double ony,
                      bool inverted, const ShadowMap *cast = nullptr)
{
    const Sample s = sample(ref, onx, ony);
    float direct = light.direct(s.x, s.y, s.z);
    if (cast && direct > 0.0f)
        direct *= 1.0f - light.shadows * (1.0f - sampleMap(cast->lit, cast->w, cast->h,
                                                           onx, ony));
    float c = (light.ambient + (1.0f - light.ambient) * direct) * s.valid;
    if (light.reach < 1.0f && c > 0.0f && !ref.deep.empty())
        c *= light.carries(sampleMap(ref.deep, ref.w, ref.h, onx, ony));
    return inverted ? 1.0f - c : c;
}

} // namespace LightMask

#endif // LIGHTMASK_H
