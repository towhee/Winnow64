#ifndef MODELMASK_H
#define MODELMASK_H

#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include "Utilities/modelstore.h"

/*
    GREYCARD TRIAL MASKS M1-M4 (notes/GreycardPlan.md section 4.4): one table for what
    the mask tools menu offers, what a submask is called, which model files it needs and
    how MW::ensureModelMask builds it. isRory-only, offered while G::greycard.trialsOn();
    a saved submask whose trial is off or whose model is absent renders blank (with an
    issue logged), as an AI mask with no model always has.

      M1  BiRefNet lite (Utilities/inference/birefnet.h)   Subject, Background
      M2  EoMT-S COCO panoptic (eomtscene.h)              Sky (skyseg + EoMT), Sky,
                                                          Water, Foliage, Mountain,
                                                          Building, People
      M3  SAM 2.1 small (sam21predictor.h)                Object -- a MaskTool::Object
                                                          with "model":"sam2.1s", drawn
                                                          and edited as Object is
      M4  SAM 3 + phrase table (sam3people.h)             the People parts

    M1, M2 and M4 are MaskTool::Model, paramsJson {"model": id, "part": id}. The ids are
    stored in sidecars and presets: append, never rename (CLAUDE.md, the published
    format). For SAM 3 the part IS the phrase the model is asked.
*/
namespace ModelMask {

struct Entry {
    const char *model;      // "birefnet" | "eomt" | "sam3"
    const char *part;
    const char *label;      // the menu's name; "... Mask" in the submask list
    const char *tip;
};

inline const char *kSam21 = "sam2.1s";      // M3's "model" value on an Object submask

/* The menu's sections, in order, each a heading and its entries. */
struct Section {
    const char *heading;
    QVector<Entry> entries;
};

inline const QVector<Section> &sections()
{
    static const QVector<Section> s = {
        {"Subject (BiRefNet)", {
            {"birefnet", "subject", "Subject (BiRefNet)",
             "Greycard trial M1: BiRefNet lite finds the subject, in place of U^2-Net."},
            {"birefnet", "background", "Background (BiRefNet)",
             "Greycard trial M1: everything but BiRefNet lite's subject."}}},
        {"Scene (EoMT)", {
            {"eomt", "skyfused", "Sky (skyseg + EoMT)",
             "Greycard trial M2: Winnow's sky matte with EoMT's sky in place of "
             "SegFormer's (whose license is non-commercial)."},
            {"eomt", "sky", "Sky (EoMT)",
             "Greycard trial M2: EoMT's own sky, gated: none when it is not sure."},
            {"eomt", "water", "Water (EoMT)", "Greycard trial M2: river, sea and water."},
            {"eomt", "foliage", "Foliage (EoMT)", "Greycard trial M2: trees and bushes."},
            {"eomt", "mountain", "Mountain (EoMT)", "Greycard trial M2: hills and mountains."},
            {"eomt", "building", "Building (EoMT)", "Greycard trial M2: buildings, houses "
             "and roofs."},
            {"eomt", "people", "People (EoMT)", "Greycard trial M2: every person, as one "
             "class (Winnow's addition; its gate is untuned)."}}},
        {"People (SAM 3)", {
            {"sam3", "person", "Person (SAM 3)", "Greycard trial M4: every person."},
            {"sam3", "face", "Face (SAM 3)", ""},
            {"sam3", "facial skin", "Facial Skin (SAM 3)", ""},
            {"sam3", "eyebrows", "Eyebrows (SAM 3)", ""},
            {"sam3", "eyes", "Eyes (SAM 3)", ""},
            {"sam3", "iris of the eye", "Iris (SAM 3)",
             "Found in a close crop of each eye of each face."},
            {"sam3", "lips", "Lips (SAM 3)", "Found in a close crop of each mouth."},
            {"sam3", "teeth", "Teeth (SAM 3)", "Found in a close crop of each mouth."},
            {"sam3", "skin", "Skin (SAM 3)", ""},
            {"sam3", "hair", "Hair (SAM 3)", ""},
            {"sam3", "hands", "Hands (SAM 3)", ""},
            {"sam3", "upper body clothing", "Top (SAM 3)", ""},
            {"sam3", "lower body clothing", "Bottoms (SAM 3)", ""},
            {"sam3", "shoes", "Shoes (SAM 3)", ""},
            {"sam3", "clothing", "All Clothing (SAM 3)", ""}}},
    };
    return s;
}

inline QString paramsJson(const QString &model, const QString &part)
{
    QJsonObject o;
    o["model"] = model;
    o["part"] = part;
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

inline void parse(const QString &json, QString &model, QString &part)
{
    const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
    model = o.value("model").toString();
    part = o.value("part").toString();
}

inline const Entry *find(const QString &model, const QString &part)
{
    for (const Section &s : sections())
        for (const Entry &e : s.entries)
            if (model == QLatin1String(e.model) && part == QLatin1String(e.part)) return &e;
    return nullptr;
}

/* The submask's name: the menu's label, or the stored ids for one this build lacks. */
inline QString label(const QString &json)
{
    QString model, part;
    parse(json, model, part);
    if (const Entry *e = find(model, part)) return QString::fromUtf8(e->label);
    return QString("%1 %2").arg(model, part).trimmed();
}

/* Is an Object submask the SAM 2.1 trial's (M3)? */
inline bool isSam21Object(const QString &json)
{
    return QJsonDocument::fromJson(json.toUtf8()).object().value("model").toString()
           == QLatin1String(kSam21);
}

/* The model files a model id needs (all must be present). */
inline QVector<ModelStore::Model> files(const QString &model)
{
    using M = ModelStore::Model;
    if (model == QLatin1String("birefnet")) return {M::BiRefNetLite};
    if (model == QLatin1String("eomt"))     return {M::EomtCoco};
    if (model == QLatin1String("sam3"))     return {M::Sam3Encoder, M::Sam3Decoder,
                                                    M::Sam3Presets};
    if (model == QLatin1String(kSam21))     return {M::Sam21Encoder, M::Sam21EncoderData,
                                                    M::Sam21Decoder, M::Sam21DecoderData};
    return {};
}

} // namespace ModelMask

#endif // MODELMASK_H
