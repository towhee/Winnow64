/*
    Annotation settings in develop presets and Copy / Paste Settings: what a text, a shape
    or paint looks like (Develop/Layers/annotationstyle.h), the store that keeps it
    (DevelopPresets), and the checklist it is ticked in (SaveDevelopPresetDlg).

    THE KEYS ARE A PUBLISHED FORMAT, so they are written out here: one that is renamed in
    the header would quietly drop that setting from every preset there is. And a preset is
    PARTIAL: what was not ticked must come through untouched.
*/

#include <QtTest>
#include <QSettings>
#include <QTemporaryDir>

#include "Develop/Layers/annotationstyle.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Presets/developpresets.h"
#include "Dialogs/savedeveloppresetdlg.h"

using namespace AnnotationStyle;
using LayerDrawing::Align;

namespace {

const QSizeF kFrame(6000, 4000);

/* As they come back from settings.ini: every value a string. */
QVariantHash asRead(const QVariantHash &style)
{
    QVariantHash r;
    for (auto it = style.constBegin(); it != style.constEnd(); ++it)
        r.insert(it.key(), it.value().toString());
    return r;
}

Drawing words(const QString &text)
{
    Drawing d;
    d.kind = Kind::Text;
    d.font = LayerDrawing::FirstFamily();
    d.style = LayerDrawing::StyleFor(d.font, QString());
    d.text = text;
    d.at = QPointF(0.4, 0.3);
    LayerDrawing::MakeLetters(d);
    return d;
}

Drawing styledWords()
{
    Drawing d = words("Great Blue\nHeron");
    d.size = 0.031;
    d.fill = 0xffcc2200;
    d.align = Align::Right;
    d.leading = 95.0;
    d.spacing = 7.0;
    d.outlined = true;
    d.outline = 0xff102030;
    d.width = 0.0015;
    d.shaded = true;
    d.strength = 71.0;
    d.softness = 0.004;
    d.distance = 0.006;
    LayerDrawing::MakeLetters(d);
    return d;
}

Drawing shapeOf(Kind kind)
{
    Drawing d;
    d.kind = kind;
    d.filled = false;
    d.outlined = true;
    d.outline = 0xff00aa00;
    d.width = 0.004;
    d.box = QRectF(0.2, 0.2, 0.3, 0.1);
    d.from = QPointF(0.2, 0.3);
    d.to = QPointF(0.5, 0.3);
    return d;
}

PixelContent layerOf(const Drawing &d, double scale = 1.0)
{
    PixelContent c = LayerTransform::freshPaint(kFrame);
    c.size *= scale;
    c.drawing = LayerDrawing::ToJson(d);
    return c;
}

/* What is on it, looked at as a preset would. */
QVariantHash lookOf(const PixelContent &c)
{
    return styleOf(*LayerDrawing::Read(c.drawing),
                   LayerTransform::unitOf(c, kFrame) / kFrame.width());
}

Drawing nextLike(Kind kind)
{
    Drawing d;
    d.kind = kind;
    return d;
}

} // namespace

class TstAnnotationStyle : public QObject
{
    Q_OBJECT

private slots:
    void theKeys();
    void aTextTakesAll();
    void theWordsAndThePlaceStay();
    void onlyWhatIsTicked();
    void theSameSizeOnThePhoto();
    void aFontThatIsNotHere();
    void aShapeTakesAll();
    void aLineAndABox();
    void itIsAlwaysSeen();
    void theKindOnlyWhenTicked();
    void damagedOnesAreLeftOut();
    void severalThatDiffer();
    void updatingAddsNothing();
    void inTheStore();
    void theChecklist();
};

void TstAnnotationStyle::theKeys()
{
    const QVariantHash text = styleOf(styledWords(), 1.0);
    const QSet<QString> want = {
        "textFont", "textFontStyle", "textSize", "textColor", "textAlign", "textLines",
        "textLetters", "textOutlined", "textOutline", "textWidth", "textShadow",
        "textShadowStrength", "textShadowSoftness", "textShadowDistance"};
    QCOMPARE(QSet<QString>(text.keyBegin(), text.keyEnd()), want);

    Drawing box = shapeOf(Kind::Rect);
    box.filled = box.shaded = true;
    const QVariantHash shape = styleOf(box, 1.0);
    const QSet<QString> wantShape = {
        "shapeType", "shapeFilled", "shapeFill", "shapeOutlined", "shapeOutline",
        "shapeWidth", "shapeCorner", "shapeShadow", "shapeShadowStrength",
        "shapeShadowSoftness", "shapeShadowDistance"};
    QCOMPARE(QSet<QString>(shape.keyBegin(), shape.keyEnd()), wantShape);

    /* Every one of them has a tick, and none has two. */
    QVariantHash all = text;
    all.insert(shape);
    all.insert(paintStyle(0xff123456, 2.0, 40.0, 100.0));
    all.insert({{"shapeHeads", 2}, {"textOpacity", 80}, {"shapeOpacity", 70},
                {"paintOpacity", 60}});
    QStringList fields;
    QSet<QString> ticks;
    for (Of what : kAll)
        for (const Leaf &leaf : leavesOf(what)) {
            QVERIFY(!ticks.contains(leaf.key));
            ticks.insert(leaf.key);
            fields += leaf.fields;
        }
    QCOMPARE(fields.size(), all.size());
    for (const QString &f : std::as_const(fields)) QVERIFY2(all.contains(f), qPrintable(f));
    QCOMPARE(ticked(all, ticks), all);
}

void TstAnnotationStyle::aTextTakesAll()
{
    const QVariantHash style = asRead(styleOf(styledWords(), 1.0));
    const PixelContent to = dressed(layerOf(words("Loon")), style, nextLike(Kind::Text), 1,
                                    kFrame);
    Shared both;
    both.add(styleOf(styledWords(), 1.0));
    both.add(lookOf(to));
    QVERIFY2(both.mixed.isEmpty(), qPrintable(both.mixed.values().join(' ')));
}

void TstAnnotationStyle::theWordsAndThePlaceStay()
{
    const Drawing was = words("Loon\non a lake");
    const QVariantHash style = styleOf(styledWords(), 1.0);
    const auto is = LayerDrawing::Read(
        dressed(layerOf(was), style, nextLike(Kind::Text), 1, kFrame).drawing);
    QCOMPARE(is->text, was.text);
    /* From left to right: its left edge stays where it was. */
    const double before = was.at.x() + was.letters.box.left() * was.size;
    const double after = is->at.x() + is->letters.box.left() * is->size;
    QVERIFY2(std::abs(before - after) < 1e-4, qPrintable(QString::number(after - before)));
    QCOMPARE(is->at.y(), was.at.y());
}

void TstAnnotationStyle::onlyWhatIsTicked()
{
    const Drawing was = styledWords();
    const QVariantHash red = {{"textColor", "#ff0000"}};
    Drawing want = was;
    want.fill = 0xffff0000;
    QCOMPARE(dressed(layerOf(was), red, nextLike(Kind::Text), 1, kFrame).drawing,
             LayerDrawing::ToJson(want));
    /* And nothing of a shape's style. */
    const QVariantHash shape = styleOf(shapeOf(Kind::Rect), 1.0);
    QCOMPARE(dressed(layerOf(was), shape, nextLike(Kind::Text), 1, kFrame), layerOf(was));

    const QVariantHash all = styleOf(was, 1.0);
    QCOMPARE(ticked(all, {"textOutline"}).size(), 3);       // with its color and width
    QCOMPARE(ticked(all, {"textColor"}), (QVariantHash{{"textColor", "#cc2200"}}));
}

void TstAnnotationStyle::theSameSizeOnThePhoto()
{
    /* On a layer that Move made half as large. */
    const QVariantHash style = styleOf(styledWords(), 1.0);
    const QVariantHash is = lookOf(dressed(layerOf(words("Loon"), 0.5), style,
                                           nextLike(Kind::Text), 1, kFrame));
    for (const char *key : {"textSize", "textWidth", "textShadowSoftness",
                            "textShadowDistance"})
        QVERIFY2(std::abs(is.value(key).toDouble() - style.value(key).toDouble()) < 1e-6,
                 key);
}

void TstAnnotationStyle::aFontThatIsNotHere()
{
    QVariantHash style = styleOf(styledWords(), 1.0);
    style["textFont"] = "No Such Font 1234";
    const Drawing was = words("Loon");
    int trouble = 0;
    const auto is = LayerDrawing::Read(
        dressed(layerOf(was), style, nextLike(Kind::Text), 1, kFrame, &trouble).drawing);
    QCOMPARE(trouble, int(StyleFontMissing));
    QCOMPARE(is->font, was.font);
    QCOMPARE(is->style, was.style);
    QCOMPARE(is->fill, QRgb(0xffcc2200));                   // the rest of it is used
    QCOMPARE(is->align, Align::Right);

    /* The text's own is not: its letters stay as they were made. */
    Drawing foreign = was;
    foreign.font = "No Such Font 1234";
    trouble = 0;
    const auto kept = LayerDrawing::Read(
        dressed(layerOf(foreign), {{"textLetters", 20.0}, {"textColor", "#00ff00"}},
                nextLike(Kind::Text), 1, kFrame, &trouble).drawing);
    QCOMPARE(trouble, int(OwnFontMissing));
    QCOMPARE(kept->spacing, was.spacing);
    QCOMPARE(kept->fill, QRgb(0xff00ff00));
    QCOMPARE(kept->letters.places.size(), was.letters.places.size());

    Drawing next = words("");
    const QString font = next.font;
    QCOMPARE(dressNext(next, style), int(StyleFontMissing));
    QCOMPARE(next.font, font);
}

void TstAnnotationStyle::aShapeTakesAll()
{
    Drawing from = shapeOf(Kind::Rect);
    from.filled = from.shaded = true;
    from.fill = 0xff884422;
    from.corner = 35.0;
    from.strength = 20.0;
    const QVariantHash style = asRead(styleOf(from, 1.0));
    Drawing to = shapeOf(Kind::Rect);
    to.box = QRectF(0.1, 0.1, 0.05, 0.4);
    const auto is = LayerDrawing::Read(
        dressed(layerOf(to), style, nextLike(Kind::Rect), 1, kFrame).drawing);
    QCOMPARE(styleOf(*is, 1.0), styleOf(from, 1.0));
    QCOMPARE(is->box, to.box);                              // as large, and where it was
}

void TstAnnotationStyle::aLineAndABox()
{
    Drawing arrow = shapeOf(Kind::Line);
    arrow.heads = 2;
    arrow.outline = 0xffff0000;
    arrow.width = 0.01;
    QVariantHash style = styleOf(arrow, 1.0);
    QVERIFY(!style.contains("shapeFilled") && !style.contains("shapeOutlined"));
    style.remove("shapeType");

    /* A line's color is the color of a box's outline, if it has one. */
    auto is = LayerDrawing::Read(dressed(layerOf(shapeOf(Kind::Ellipse)), style,
                                         nextLike(Kind::Rect), 1, kFrame).drawing);
    QCOMPARE(is->outline, arrow.outline);
    QVERIFY(!is->filled && is->heads == 0);
    Drawing solid = shapeOf(Kind::Rect);
    solid.filled = true;
    solid.outlined = false;
    QCOMPARE(dressed(layerOf(solid), style, nextLike(Kind::Rect), 1, kFrame).drawing,
             LayerDrawing::ToJson(solid));

    /* A box's style on an arrow: no fill, and it keeps its heads. */
    Drawing box = shapeOf(Kind::Rect);
    box.filled = true;
    QVariantHash boxed = styleOf(box, 1.0);
    boxed.remove("shapeType");
    is = LayerDrawing::Read(dressed(layerOf(arrow), boxed, nextLike(Kind::Rect), 1,
                                    kFrame).drawing);
    QCOMPARE(is->kind, Kind::Line);
    QCOMPARE(is->heads, 2);
    QCOMPARE(is->outline, box.outline);
}

void TstAnnotationStyle::itIsAlwaysSeen()
{
    Drawing solid = shapeOf(Kind::Rect);
    solid.filled = true;
    solid.outlined = false;
    auto is = LayerDrawing::Read(dressed(layerOf(solid), {{"shapeFilled", false}},
                                         nextLike(Kind::Rect), 1, kFrame).drawing);
    QVERIFY(is->filled);
    /* Unless the style gives it an outline: as the next one's, where it says no more. */
    Drawing next = nextLike(Kind::Rect);
    next.outline = 0xff0000ff;
    next.width = 0.02;
    is = LayerDrawing::Read(dressed(layerOf(solid), {{"shapeFilled", false},
                                                     {"shapeOutlined", true}},
                                    next, 1, kFrame).drawing);
    QVERIFY(!is->filled && is->outlined);
    QCOMPARE(is->outline, next.outline);
    QCOMPARE(is->width, next.width);
}

void TstAnnotationStyle::theKindOnlyWhenTicked()
{
    Drawing arrow = shapeOf(Kind::Line);
    arrow.heads = 2;
    Shared s;
    s.add(styleOf(arrow, 1.0));
    for (const Leaf &leaf : leavesOf(Of::Shape))
        if (has(s.style, leaf)) QCOMPARE(s.starts(leaf), leaf.key != "shapeType");

    const PixelContent box = layerOf(shapeOf(Kind::Rect));
    const auto is = LayerDrawing::Read(dressed(box, s.style, nextLike(Kind::Rect), 1,
                                               kFrame).drawing);
    QCOMPARE(int(ShapeEdit::typeOf(*is)), int(ShapeEdit::Arrow));
    QCOMPARE(is->heads, 2);
}

void TstAnnotationStyle::damagedOnesAreLeftOut()
{
    const Drawing was = styledWords();
    const QVariantHash bad = {{"textColor", "reddish"}, {"textSize", "nan"},
                              {"textLines", "wide"}, {"textAlign", "diagonal"},
                              {"textFontStyle", "No Such Style"}, {"fromTheFuture", 3}};
    QCOMPARE(dressed(layerOf(was), bad, nextLike(Kind::Text), 1, kFrame).drawing,
             LayerDrawing::ToJson(was));
    const auto is = LayerDrawing::Read(dressed(layerOf(was), {{"textSize", 1e9}},
                                               nextLike(Kind::Text), 1, kFrame).drawing);
    QCOMPARE(is->size, 1.0);
}

void TstAnnotationStyle::severalThatDiffer()
{
    Drawing one = styledWords(), two = styledWords();
    two.fill = 0xff000000;
    two.width *= 1.00001;                               // the rounding of a scaled layer
    Shared s;
    s.add(styleOf(one, 1.0));
    s.add(styleOf(two, 1.0));
    QCOMPARE(s.mixed, QSet<QString>{"textColor"});
    QCOMPARE(s.style.value("textColor").toString(), QString("#cc2200"));
    for (const Leaf &leaf : leavesOf(Of::Text)) {
        if (leaf.key == "textOpacity") continue;
        QCOMPARE(s.starts(leaf), leaf.key != "textColor");
    }
    const Leaf opacity = leavesOf(Of::Text).at(4);
    QCOMPARE(opacity.key, QString("textOpacity"));
    s.style.insert("textOpacity", 100);
    QVERIFY(!s.starts(opacity));
    s.style.insert("textOpacity", 60);
    QVERIFY(s.starts(opacity));
}

void TstAnnotationStyle::updatingAddsNothing()
{
    const QVariantHash had = {{"textColor", "#ffffff"}, {"textOutlined", true},
                              {"textOutline", "#000000"}, {"textWidth", 0.01},
                              {"shapeFill", "#123456"}};
    Drawing d = styledWords();
    d.outlined = false;
    const QVariantHash want = {{"textColor", "#cc2200"}, {"textOutlined", false},
                               {"shapeFill", "#123456"}};
    QCOMPARE(refilled(had, styleOf(d, 1.0)), want);
}

void TstAnnotationStyle::inTheStore()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    DevelopPresets store(&settings);
    DevelopPreset p;
    p.name = "Caption";
    p.annotation = styleOf(styledWords(), 1.0);
    QVERIFY(!p.isEmpty() && !p.hasDevelop());
    QVERIFY(store.write(p));
    settings.sync();

    QSettings again(dir.filePath("settings.ini"), QSettings::IniFormat);
    const DevelopPreset q = DevelopPresets(&again).read("Caption");
    QCOMPARE(asRead(q.annotation), asRead(p.annotation));
    QVERIFY(q.params.isEmpty() && q.globals.isEmpty());

    /* One without them, over it: nothing is left behind. */
    p.annotation.clear();
    p.params.insert("exposure", 0.5);
    QVERIFY(store.write(p));
    QVERIFY(store.read("Caption").annotation.isEmpty());

    /* Copy Settings, with nothing but these. */
    QVERIFY(!store.hasClipboard());
    DevelopPreset copied;
    copied.annotation = {{"textColor", "#ff0000"}};
    store.writeClipboard(copied);
    QVERIFY(store.hasClipboard());
}

void TstAnnotationStyle::theChecklist()
{
    const QVector<PresetGroup> groups = {
        {"Shapes", true, true, {{"fill", "Fill"}, {"heads", "Heads"}, {"width", "Width"}}},
        {"Basic", true, true, {{"exposure", "Exposure"}}}};
    PresetScope base, arrows;
    base.name = "Base";
    base.changed = {"exposure"};
    base.missing = {{"fill", "none"}, {"heads", "none"}, {"width", "none"}};
    arrows.name = "Arrow";
    arrows.changed = {"heads", "width"};
    arrows.missing = {{"fill", "no such setting"}};

    SaveDevelopPresetDlg dlg(groups, {base, arrows}, 1, {},
                             SaveDevelopPresetDlg::Mode::CopySettings);
    auto *tree = dlg.findChild<QTreeWidget *>();
    auto *combo = dlg.findChild<QComboBox *>();
    QVERIFY(tree && combo);
    QTreeWidgetItem *shapes = tree->topLevelItem(0);
    using Picked = QHash<QString, QSet<QString>>;
    QCOMPARE(dlg.selected(), (Picked{{"Shapes", {"heads", "width"}}}));
    QVERIFY(shapes->child(0)->isDisabled());
    QCOMPARE(shapes->child(0)->toolTip(0), QString("no such setting"));
    QCOMPARE(shapes->checkState(0), Qt::Checked);           // all that it has

    /* A click on the group's box goes both ways, and never checks the greyed one. */
    shapes->setCheckState(0, Qt::Unchecked);
    QCOMPARE(dlg.selected(), Picked());
    shapes->setCheckState(0, Qt::Checked);
    QCOMPARE(shapes->child(0)->checkState(0), Qt::Unchecked);
    QCOMPARE(dlg.selected(), (Picked{{"Shapes", {"heads", "width"}}}));

    combo->setCurrentIndex(0);
    QVERIFY(shapes->isDisabled() && !shapes->isExpanded());
    QCOMPARE(shapes->toolTip(0), QString("none"));
    QVERIFY(!tree->itemWidget(shapes, 1)->isEnabled());
    QCOMPARE(dlg.selected(), (Picked{{"Basic", {"exposure"}}}));
    for (QPushButton *b : dlg.findChildren<QPushButton *>())
        if (b->text() == "Select all") b->click();
    QCOMPARE(dlg.selected(), (Picked{{"Basic", {"exposure"}}}));

    combo->setCurrentIndex(1);
    QVERIFY(!shapes->isDisabled() && !shapes->child(1)->isDisabled());
    QCOMPARE(dlg.selected(), (Picked{{"Shapes", {"heads", "width"}}}));
}

QTEST_MAIN(TstAnnotationStyle)
#include "tst_annotationstyle.moc"
