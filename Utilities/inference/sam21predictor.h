#ifndef SAM21PREDICTOR_H
#define SAM21PREDICTOR_H

#include <memory>
#include <vector>
#include <QImage>
#include <QString>
#include "Utilities/inference/inferencebackend.h"

class InferenceSession;

/*
    GREYCARD TRIAL M3: the Object mask on SAM 2.1 Hiera SMALL (Meta, Apache-2.0; the
    onnx-community export greycard ships) in place of Winnow's SAM 2 tiny on cv::dnn
    (Utilities/objectmaskpredictor.h). The same two phases and the same caller contract
    as ObjectMaskPredictor, so MW::ensureObjectMask drives either: setImage() once an
    image (the encoder), refine() once a brush edit (the decoder). Ported from
    greycard's sam.rs (crates/greycard-ai/src, GPL-3.0-or-later).

    Contract (checked against the files):
      vision_encoder.onnx  pixel_values [1,3,1024,1024] (stretched, /255, ImageNet)
                           -> image_embeddings.0 [1,32,256,256], .1 [1,64,128,128],
                              .2 [1,256,64,64]
      prompt_encoder_mask_decoder.onnx
                           input_points [1,1,n,2] (1024-square pixels), input_labels
                           [1,1,n] int64 (1 inside, 0 outside), input_boxes [1,b,4]
                           (x0,y0,x1,y1), the three embeddings
                           -> iou_scores [1,1,3], pred_masks [1,1,3,256,256] logits
    The best of the three candidates by iou_scores, as greycard and Winnow's SAM 2 both
    take it. Each .onnx loads its .onnx_data from beside it (ModelStore keeps them in
    one subdirectory).

    THE PROMPT. This export has no dense mask input, so the traced silhouette cannot be
    handed over as ObjectMaskPredictor's three-level prompt. It becomes what greycard's
    Object tool sends: the trace's box, plus up to three clicks deep inside it (the
    distance transform's peaks of the fill less the painted band, far apart). The
    answer is then KEPT INSIDE the trace: outside the fill and its band, grown by the
    bridge, is background -- the user drew around the object, so SAM is not allowed to
    take more than that. Cleanup (largest part, holes filled) and the edge (SegRefine
    AlphaLogits) are Winnow's, as for SAM 2.

    CPU (InferenceDevice::CPU), as greycard runs SAM: Core ML would only add sessions.
*/
class Sam21Predictor
{
public:
    Sam21Predictor(const QString &encoderPath, const QString &decoderPath);
    ~Sam21Predictor();

    bool isLoaded() const;
    bool hasImage() const { return imageSet; }

    /* As ObjectMaskPredictor::setImage: encode the (possibly cropped) guide once. */
    bool setImage(const QImage &image);

    /* As ObjectMaskPredictor::refine: fillCov / bandCov are bw x bh over the cached
       guide's region; cov comes back at the guide's size. */
    bool refine(const std::vector<float> &fillCov, const std::vector<float> &bandCov,
                int bw, int bh, std::vector<float> &cov, int &w, int &h);

    static constexpr int kSize = 1024, kMask = 256;

private:
    std::unique_ptr<InferenceSession> encoder;
    std::unique_ptr<InferenceSession> decoder;
    Tensor emb0, emb1, emb2;       // the encoder's three maps, kept for the decodes
    QImage guideImage;
    bool   imageSet = false;
};

#endif // SAM21PREDICTOR_H
