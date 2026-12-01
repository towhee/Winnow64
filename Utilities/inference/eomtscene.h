#ifndef EOMTSCENE_H
#define EOMTSCENE_H

#include <memory>
#include <vector>
#include <cstdint>
#include <QImage>
#include <QString>

class InferenceSession;

/*
    SCENE (EoMT), a model mask: the scene from EoMT-S (Kerssies et al. 2025, MIT;
    DINOv2 backbone, Apache-2.0), COCO panoptic at 640, greycard's ONNX export. ONE run labels every pixel
    among COCO's 133 classes, and the Sky, Water, Foliage, Mountain, Building and People
    masks are all read from that one labeling (Model masks, Develop/modelmask.h). It is
    also the semantic half of "Sky (skyseg + EoMT)", where its soft sky map takes the
    place of SegFormer-B4's (whose NVIDIA license is non-commercial) in Winnow's own sky
    matte (Utilities/skyrefine.h).

    Ported from greycard's sky.rs and landscape.rs (crates/greycard-ai/src, GPL-3.0-or-
    later). The labeling rule and the gates are theirs, with their constants:

    1. Letterbox: the photo resized to 640 on its long side, padded black (normalized
       zero) at the right or bottom, /255, ImageNet mean and std.
    2. The model: class_queries_logits [1,200,134] and masks_queries_logits
       [1,200,160,160] over the padded square.
    3. Queries: each one's softmax over the 134 classes, "no object" (the last) left out
       of its best. KEPT at a best of 0.5 or more. A sky query is SURE at 0.98; a kept
       sky query under that labels its pixels DOUBT, not sky (greycard's guard against
       a defocused bluish slope), and adds nothing to the sky map.
    4. Labeling, at 1024 on the long side (kWork): each query's mask logits cropped to
       the photo's part of the square, bilinear (half-pixel centers), sigmoid m. A pixel
       goes to the kept query with the highest best * m, and is labeled only when that
       query's own m >= 0.5. NOT transformers' panoptic post-processor, which gives the
       whole frame to a query that is alone above its threshold.
         sky      = sum(sure sky q: p_sky * m) / sum(all q: p_any * m)
         skyKept  = the same over the KEPT queries' denominator
         group g  = sum(kept q in g: p_g * m) / sum(kept q: p_any * m)
    5. Gates. Sky: a sure sky query; a core (labeled sky where skyKept > 0.8, eroded by
       1% of the long side) of 0.25% of the frame; 0.5% of the frame labeled sky; that
       sky within the erosion's reach of the top or a side. A group: something labeled
       it; the mean of the winning query's best over its pixels at or above its bar
       (Water 0.85, Foliage 0.93, Mountain 0.93, Building 0.90); and the same 0.25% core
       of its soft map over 0.8. Fail any and there is no mask -- "a mask on a frame with
       no sky is worse than no mask".

    NOT PORTED (said in Documentation.md): greycard's SAM-seeded sky outline and its
    color-line matte (matte.rs), and Foliage cut by the found sky. Here every shape is
    its labels feathered at the Subject rule (greycard's own fallback, sky::feathered)
    and "Sky (skyseg + EoMT)" uses Winnow's sky matte instead. PEOPLE is Winnow's
    addition (class 0, "person"), with Building's bar of 0.90, untuned; greycard reads
    people from SAM 3 instead (trial M4). The letterbox resize is OpenCV's area filter,
    not greycard's antialiased triangle.

    CPU: the export is not tried on Core ML.
*/
class EomtScene
{
public:
    enum Group { Water = 0, Foliage, Mountain, Building, People, GroupCount };

    /* One labeling pass, at `w` x `h` (kWork on the long side, or the photo's own). */
    struct Labels {
        int w = 0, h = 0;
        std::vector<uint8_t> labels;         // class, kUnlabeled, or kDoubt
        std::vector<float>   win;            // the winning kept query's best, 0 if none
        std::vector<float>   sky;            // soft sky over every query
        std::vector<float>   skyKept;        // soft sky over the kept queries
        std::vector<float>   groups[GroupCount];
        float sure = 0.0f;                   // best class probability of a kept sky query
        bool valid() const { return w > 0 && h > 0 && labels.size() == size_t(w) * h; }
    };

    /* Why a gate refused, or empty when it passed; area/mean/core for the log. */
    struct Gate {
        bool    ok = false;
        QString why;
        float   area = 0.0f, mean = 0.0f, core = 0.0f;
    };

    explicit EomtScene(const QString &onnxPath);
    ~EomtScene();
    bool isLoaded() const;

    /* Run the model on the developed, output-oriented guide and label it. */
    bool run(const QImage &image, Labels &out);

    /* Steps 3-4 on the model's raw answer, for a photo that took contentW x contentH of
       the 640 square. Pure: the unit test feeds it synthetic logits. */
    static void label(const std::vector<float> &classLogits,
                      const std::vector<float> &maskLogits,
                      int contentW, int contentH, int w, int h, Labels &out);

    static Gate skyGate(const Labels &l);
    static Gate groupGate(const Labels &l, Group g);

    /* The labeled pixels of the sky (one or nothing), w x h. */
    static std::vector<float> skyOutline(const Labels &l);
    /* The labeled pixels of a group, w x h. */
    static std::vector<float> groupOutline(const Labels &l, Group g);

    static const char *groupName(Group g);   // "water", ..., "people"
    static bool groupOfName(const QString &name, Group &g);

    /* COCO panoptic ids (detectron2's contiguous numbering). */
    static constexpr int kSize = 640, kQueries = 200, kClasses = 134, kMaskSide = 160;
    static constexpr int kWork = 1024;
    static constexpr uint8_t kSkyClass = 119, kUnlabeled = 255, kDoubt = 254;
    static constexpr float kKeep = 0.5f, kSure = 0.98f, kConfident = 0.8f;
    static constexpr float kMinCore = 0.0025f, kMinArea = 0.005f, kCoreErosion = 0.01f;

private:
    std::unique_ptr<InferenceSession> session;
};

#endif // EOMTSCENE_H
