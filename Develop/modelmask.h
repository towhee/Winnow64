#ifndef MODELMASK_H
#define MODELMASK_H

#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include "Utilities/modelstore.h"

/*
    THE MODEL MASKS: one table for what the mask tools menu offers beside Winnow's own
    Subject, Sky and Object (a submenu per model, named for what it finds), what a submask
    is called, which model files it needs and how MW::ensureModelMask builds it. Ported
    from greycard (greycard trials M1-M4 until 2026-11-30; notes/GreycardPlan.md section
    4.4). A saved submask whose model is absent renders blank (with an issue logged), as
    an AI mask with no model always has; choosing one offers the download.

      M1  BiRefNet lite (Utilities/inference/birefnet.h)   Subject, Background
      M2  EoMT-S COCO panoptic (eomtscene.h)              Sky (skyseg + EoMT), Sky,
                                                          Water, Foliage, Mountain,
                                                          Building, People
      M3  SAM 2.1 small (sam21predictor.h)                Object -- a MaskTool::Object
                                                          with "model":"sam2.1s", drawn
                                                          and edited as Object is
      M4  SAM 3 + phrase table (sam3people.h)             the People parts
          SAM 3 + language encoder (sam3people.h)         Custom: a typed phrase

    M1, M2 and M4 are MaskTool::Model, paramsJson {"model": id, "part": id}. The ids are
    stored in sidecars and presets: append, never rename (CLAUDE.md, the published
    format). For SAM 3 the part IS the phrase the model is asked.

    NO MODEL NAMES ON SCREEN (user's call, 2026-12-22): a label, tip or notice says what a
    mask finds or how it does it ("Subject (detailed)"), never BiRefNet, EoMT or SAM. The
    issue log and the license notices do name them. tst_modelmasks checks this table,
    tst_modelstore the download titles.

    CUSTOM (SAM 3) is model "sam3text", its part the phrase the user typed, as typed. It
    is not in sections(): the menu offers it as one item (chooseMaskTool asks for the
    phrase), and the panel's Find row changes it. A separate model id so only a Custom
    submask needs the language encoder's download.
*/
namespace ModelMask {

struct Entry {
    const char *model;      // "birefnet" | "eomt" | "sam3"
    const char *part;
    const char *label;      // the menu's name; "... Mask" in the submask list
    const char *tip;
};

inline const char *kSam21 = "sam2.1s";      // Object (SAM 2.1)'s "model" value
inline const char *kSam3Text = "sam3text";  // Custom (SAM 3)'s "model" value
inline const char *kCustomLabel = "Custom";

/* The menu's sections, in order, each a heading and its entries. An alternative
   section is not a submenu: its entries are other models for tools Winnow already has,
   and each sits in the Automatic group under the tool it stands in for, as its
   "(detailed)" twin ("Subject (fast)" / "Subject (detailed)"; chooseMaskTool). */
struct Section {
    const char *heading;
    QVector<Entry> entries;
    bool alternative = false;
};

inline const QVector<Section> &sections()
{
    static const QVector<Section> s = {
        {"Subject", {
            {"birefnet", "subject", "Subject (detailed)",
             "The one to use for hair, fur and feathers: it follows fine edges and "
             "keeps them soft. Slower than Subject (fast)."},
            {"birefnet", "background", "Background (detailed)",
             "Everything but the subject that Subject (detailed) finds."}}, true},
        {"Scene", {
            /* No sky: "Sky (skyseg + EoMT)" and "Sky (EoMT)" were removed for poor
               quality (2026-12-04); Winnow's Sky is the sky mask, and chooseMaskTool lists it
               in this submenu after Mountain. */
            {"eomt", "water", "Water", "River, sea and water."},
            {"eomt", "foliage", "Foliage", "Trees and bushes."},
            {"eomt", "mountain", "Mountain", "Hills and mountains."},
            {"eomt", "building", "Building", "Buildings, houses "
             "and roofs."},
            {"eomt", "people", "People", "Every person, as one "
             "class (Winnow's addition; its gate is untuned)."}}},
        {"People", {
            {"sam3", "person", "Person", "Every person."},
            {"sam3", "face", "Face", ""},
            {"sam3", "facial skin", "Facial Skin", ""},
            {"sam3", "eyebrows", "Eyebrows", ""},
            {"sam3", "eyes", "Eyes", ""},
            {"sam3", "iris of the eye", "Iris",
             "Found in a close crop of each eye of each face."},
            {"sam3", "lips", "Lips", "Found in a close crop of each mouth."},
            {"sam3", "teeth", "Teeth", "Found in a close crop of each mouth."},
            {"sam3", "skin", "Skin", ""},
            {"sam3", "hair", "Hair", ""}}},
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

/* Is it a Custom (SAM 3) submask? */
inline bool isCustom(const QString &json)
{
    QString model, part;
    parse(json, model, part);
    return model == QLatin1String(kSam3Text);
}

/* The submask's name: the menu's label, the phrase in quotes for a Custom one, or the
   stored part for one this build lacks. */
inline QString label(const QString &json)
{
    QString model, part;
    parse(json, model, part);
    if (model == QLatin1String(kSam3Text))
        return part.trimmed().isEmpty() ? QString::fromUtf8(kCustomLabel)
                                        : QStringLiteral("\u201C%1\u201D").arg(part.trimmed());
    if (const Entry *e = find(model, part)) return QString::fromUtf8(e->label);
    return part.trimmed().isEmpty() ? QStringLiteral("Unknown") : part.trimmed();
}

/* Is an Object submask Object (SAM 2.1)'s? */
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
    if (model == QLatin1String(kSam3Text))  return {M::Sam3Encoder, M::Sam3Decoder,
                                                    M::Sam3Presets, M::Sam3Language,
                                                    M::ClipMerges};
    if (model == QLatin1String(kSam21))     return {M::Sam21Encoder, M::Sam21EncoderData,
                                                    M::Sam21Decoder, M::Sam21DecoderData};
    return {};
}

} // namespace ModelMask

#endif // MODELMASK_H
