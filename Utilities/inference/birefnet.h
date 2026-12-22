#ifndef BIREFNET_H
#define BIREFNET_H

#include <memory>
#include <vector>
#include <QImage>
#include <QString>

class InferenceSession;

/*
    SUBJECT (BiRefNet), a model mask: the Subject (and Background) matte from BiRefNet
    lite (Zheng et al. 2024, MIT; the onnx-community fp16 export greycard ships), beside
    Subject's U^2-Net, as a Model mask (Develop/modelmask.h). Ported from greycard's subject.rs
    (crates/greycard-ai/src, GPL-3.0-or-later).

    Contract (checked against the file): input "input_image" [1,3,1024,1024] float,
    the photo stretched to the square, /255, ImageNet mean and std; output
    "output_image" [1,1,1024,1024] float LOGITS (the graph is fp16 inside, float at its
    edges). The matte is their sigmoid, enlarged to the image's size and nothing more:
    greycard's guided filter after it (radius w/256, eps 1e-3) was dropped 2026-12-22,
    because against hand-made mattes it blurred the hair and fur the model had found.

    1024 px is all the model sees whatever it is given, so a small subject gets a second
    run on its own crop: MW::ensureModelMask, Utilities/inference/subjectcrop.h.

    CPU only (InferenceDevice::CPU): greycard found Core ML's ML Program builder refuses
    BiRefNet's dilated Conv after two minutes and more of converting (its notes §441),
    and Winnow has no WebGPU provider for greycard's rewritten file.
*/
class BiRefNet
{
public:
    explicit BiRefNet(const QString &onnxPath);
    ~BiRefNet();
    bool isLoaded() const;

    /* image: the developed, output-oriented guide, or a crop of it. cov: the subject
       matte, row-major w x h at the image's size, 0..1. False when the model is not loaded or the run
       failed (logged by the backend). */
    bool predict(const QImage &image, std::vector<float> &cov, int &w, int &h);

    static constexpr int kSize = 1024;

private:
    std::unique_ptr<InferenceSession> session;
};

#endif // BIREFNET_H
