#ifndef NORMALPREDICTOR_H
#define NORMALPREDICTOR_H

#include <QImage>
#include <QString>
#include <memory>
#include <vector>

class InferenceSession;

/*
    Which way every surface in a photo faces, and where it is: the shapes behind the
    Develop "Lighting" mask (Develop/lightmask.h). Runs MoGe-2 ViT-S (surface_shapes.onnx,
    weights CC BY-NC-SA 4.0: non-commercial) through the ONNX Runtime layer, on the CPU:
    ~1.1 s a photo on an M1 Ultra, whatever its shape, once per photo.

    WHY A MODEL OF ITS OWN. Normals can be taken from the slopes of the depth map Winnow
    already has, for no download. Compared on 19 photos (2026-12-29) those halo outside
    every outline, where the depth jumps, and no one constant gives both a face and a
    landscape believable relief. notes/Documentation.md, "Lighting mask".

    Model I/O (tools/export_surface_shapes.py): "pixels" [1,3,H,W] RGB 0..1, any H and W
    (nothing to normalize); "normal" [1,H,W,3], unit, x right, y down, z to the camera;
    "mask" [1,H,W], how sure the model is that there is a surface; "points" [1,H,W,3], x
    right, y down, z INTO the scene, up to a scale and shift of z (LightShadow::prepare).
*/
class NormalPredictor
{
public:
    explicit NormalPredictor(const QString &onnxPath);
    ~NormalPredictor();
    bool isLoaded() const;

    /* Fill normals (x, y, z, valid per pixel: LightMask::NormalRef::n), points (x, y, z
       per pixel, as the model gives them) + dims. An image over kLongEdge is reduced to
       it first. */
    bool predict(const QImage &image, std::vector<float> &normals,
                 std::vector<float> &points, int &w, int &h);

    /* The model's raw normals made ready to light: the faint grid smoothed away and its
       surface confidence turned into 0..1 validity. Separate: a test needs no model. */
    static void finish(const std::vector<float> &normal, const std::vector<float> &surface,
                       int w, int h, std::vector<float> &out);

    static constexpr int kLongEdge = 1024;

private:
    std::unique_ptr<InferenceSession> session;
};

#endif // NORMALPREDICTOR_H
