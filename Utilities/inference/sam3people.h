#ifndef SAM3PEOPLE_H
#define SAM3PEOPLE_H

#include <deque>
#include <map>
#include <memory>
#include <vector>
#include <QImage>
#include <QRect>
#include <QString>
#include "Utilities/inference/inferencebackend.h"

class InferenceSession;
class ClipTokenizer;

/*
    PEOPLE (SAM 3), a model mask: People parts from SAM 3 (Meta, the SAM License),
    asked for by name -- a phrase from a fixed table -- as a Model mask (Develop/modelmask.h). Winnow
    had these only for iPhone ProRAW (the embedded mattes). Ported from greycard's
    sam3.rs (crates/greycard-ai/src, GPL-3.0-or-later), with its Pillow resampler (see
    the notice in the .cpp, MIT-CMU).

    Three files, greycard's export: the image encoder (greycard's fp16 graph converted
    to fp32 by tools/export_sam3_fp32.py and hosted on winnow.ca; input "image"
    [3,1008,1008] uint8, the photo squashed to the square by Pillow's bilinear filter,
    exactly the bytes greycard's trial fed it), the decoder (once a phrase on an
    encoding: the four maps vision_pos_enc_2 and backbone_fpn_0..2, the phrase's
    language_mask [1,32] bool and language_features [32,1,256], and a box prompt masked
    off; out the sixteen best queries' boxes [16,4] in fractions, scores [16] (each
    query's own times the presence), presence [1] and masks [16,1,288,288] already a
    sigmoid), and the phrase table, which stands in for the language encoder:

        u32 count, then per phrase: u16 byte length, the UTF-8 phrase, 32 mask bytes
        (0/1, 1 = padding), 32 x 256 float32 features; all little-endian.

    A part is asked one of three ways (Route, greycard's):
      Whole   the preview encoded once; every instance scoring over 0.5 (SAM 3's own
              cut), united by their max, refined at the preview (radius w/256, 1e-3).
      Eye     the iris: faces on the preview; "eyes" in a 1.3x crop of each face (at
              least 256 px), split into its two largest parts; the phrase in a 2.5x
              crop of each eye (at least 96 px), refined at the crop (radius side/128,
              1e-3, which keeps the catchlight).
      Mouth   lips and teeth: the best "mouth" in each face crop, the phrase in a 1.8x
              crop of it.
    Crops are cut from the high-resolution guide, encoded at the model's square.

    NOT PORTED: greycard's choice of ONE person in a group (a color signature per
    person, faces paired with their bodies, merged bodies, Subject's matte as the
    person's edge, the unsure-gap fill). Here every part is everyone's: all the faces,
    all the hair.

    CUSTOM (SAM 3), a phrase the user types: with setLanguage() a phrase the table lacks
    is asked of SAM 3's language encoder (tokens [1,32] int64 from ClipTokenizer; out
    text_attention_mask [1,32] bool, 1 = padding, and text_memory [32,1,256] -- the
    table's own mask and features, which it reproduces) and kept for the session. The
    encoder is loaded on the first such phrase, so the People parts never pay for it.

    CPU (InferenceDevice::CPU), as greycard runs SAM 3. About 117 MB per kept encoding.
    An encoding takes 7.3 s on Quark (8.0 s under Homebrew's ORT); greycard's fp16 file
    took 10.5 s, 32 s under ORT 1.29 and would not load under Homebrew's. A decode 0.75 s.
*/
class Sam3People
{
public:
    enum class Route { Whole, Eye, Mouth };

    struct Phrase {
        QString text;
        std::vector<float> mask;        // 32 values, 1 = padding
        std::vector<float> features;    // 32 x 256
    };

    struct Instance {
        float score = 0.0f;
        float box[4] = {0, 0, 0, 0};    // x0,y0,x1,y1, fractions of the encoded picture
        std::vector<float> mask;        // 288 x 288, a sigmoid
    };

    /* A part's mask over `rect` of the high-resolution guide (its pixels), at its own
       resolution. */
    struct Piece {
        QRect rect;
        int w = 0, h = 0;
        std::vector<float> mask;
    };

    Sam3People(const QString &encoderPath, const QString &decoderPath,
               const QString &presetsPath);
    ~Sam3People();
    bool isLoaded() const;

    /* Custom phrases: the language encoder and CLIP's merge list. Loaded when a phrase
       the table lacks is first asked. */
    void setLanguage(const QString &encoderPath, const QString &mergesPath);

    /* The phrase table as read (parsePresets), empty when it did not read. */
    const std::vector<Phrase> &phrases() const { return table; }

    /* Find `phrase` by `route` on the picture: `preview` (2048 on the long side) for the
       whole-picture stages, `hiRes` (the same rendering, larger) for the crops. `key`
       names the picture as rendered: encodings kept under another key are dropped. The
       result is drawn into a raster the size of `hiRes` for a cascade route, of
       `preview` for Whole. False on a model failure; true with an empty (all zero)
       raster when nothing was found. */
    bool find(const QImage &preview, const QImage &hiRes, const QString &key,
              Route route, const QString &phrase,
              std::vector<float> &cov, int &w, int &h, QString *note = nullptr);

    /* Pure parts, for the unit test. */
    static bool parsePresets(const QByteArray &bytes, std::vector<Phrase> &out,
                             QString *error = nullptr);
    /* Pillow's Image.resize(BILINEAR) of 8-bit RGB (rows contiguous, w*3 bytes). */
    static std::vector<uint8_t> pillowBilinear(const uint8_t *rgb, int w, int h,
                                               int outW, int outH);
    /* greycard's crop rule (iris.py): a square about box (pixels), scale times its
       longer side and at least minSide, no larger than the picture, moved inside it.
       scale is a double as Python's is: 1.3f * 200 truncates to 259, not 260. */
    static QRect square(const float box[4], double scale, int picW, int picH,
                        double minSide);
    /* The parts of a 288 mask over cut, four-connected, each boxed [x0,y0,x1,y1) in
       cells; a part under three cells across is dropped. */
    static std::vector<QRect> components(const std::vector<float> &mask, int side, float cut);

    static constexpr int kSide = 1008, kMask = 288, kQueries = 16, kContext = 32,
                         kWidth = 256;
    static constexpr float kCut = 0.5f;

private:
    struct Encoding { std::vector<Tensor> maps; };
    bool encode(const QImage &image, Encoding &out);
    bool decode(const Encoding &enc, const Phrase &phrase, std::vector<Instance> &out,
                float &presence);
    /* The table's phrase, else a custom one encoded (and kept) when setLanguage gave
       the language encoder; null when neither, with *why set. */
    const Phrase *phrase(const QString &text, QString *why = nullptr);
    bool encodePhrase(const QString &text, Phrase &out, QString *why);
    const Encoding *previewEncoding(const QImage &preview, const QString &key);
    const Encoding *cropEncoding(const QImage &hiRes, const QRect &rect, const QString &key);
    bool cropPiece(const QImage &hiRes, const QRect &rect, const Phrase &p,
                   const QString &key, Piece &piece, bool &found);

    std::unique_ptr<InferenceSession> encoder;
    std::unique_ptr<InferenceSession> decoder;
    std::vector<Phrase> table;

    /* Custom phrases (setLanguage). */
    QString languagePath, mergesPath;
    bool languageTried = false;
    std::unique_ptr<InferenceSession> language;
    std::unique_ptr<ClipTokenizer> tokenizer;
    std::map<QString, Phrase> custom;           // by ClipTokenizer::clean(text)

    /* The kept encodings, all of one picture (key): the preview's and up to four
       crops', most recent last. */
    QString encKey;
    std::unique_ptr<Encoding> previewEnc;
    std::deque<std::pair<QRect, std::unique_ptr<Encoding>>> crops;
    static constexpr int kCropCapacity = 4;
};

#endif // SAM3PEOPLE_H
