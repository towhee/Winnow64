#include <QtTest>

#include "Develop/editrotate.h"

/*
    A Develop recipe follows the photo through a rotation (Develop/editrotate.h).

    Everything positional is stored normalized in the ORIENTED frame, so Cmd+] used to
    leave every crop, gradient, brush stroke and spot on different content. These pin
    the mapping for each stored form, and the property that matters most: a turn and its
    inverse leave the recipe where it was, and four quarter turns come full circle.
*/

namespace {

QJsonObject obj(const QString &json)
{
    return QJsonDocument::fromJson(json.toUtf8()).object();
}

bool isNear(double a, double b) { return qAbs(a - b) < 1e-9; }

EditStack sample()
{
    EditStack s;
    s.scopes.append(EditScope());
    EditScope mask;
    mask.name = "Mask 1";
    MaskComponent lin;
    lin.tool = int(MaskTool::LinearGradient);
    lin.paramsJson = R"({"x1":0.2,"y1":0.1,"x2":0.7,"y2":0.4})";
    MaskComponent rad;
    rad.tool = int(MaskTool::RadialGradient);
    rad.paramsJson = R"({"cx":0.3,"cy":0.6,"rx":0.1,"ry":0.25,"angle":30})";
    MaskComponent brush;
    brush.tool = int(MaskTool::Brush);
    brush.paramsJson =
        R"({"size":20,"flow":80,"strokes":[{"size":15,"erase":false,"pts":[0.1,0.2,0.3,0.4]}]})";
    mask.components << lin << rad << brush;
    s.scopes.append(mask);
    FillSpot spot;
    spot.paramsJson = R"({"size":0.05,"feather":40,"kind":"spot","pts":[0.8,0.9]})";
    s.spots << spot;
    s.geometry.cropX = 0.1; s.geometry.cropY = 0.2;
    s.geometry.cropW = 0.3; s.geometry.cropH = 0.4;
    s.geometry.hasWarp = true;
    const double q[8] = {0.05,0.1, 0.9,0.02, 0.95,0.9, 0.1,0.97};
    for (int i = 0; i < 8; ++i) s.geometry.quad[i] = q[i];
    return s;
}

// Every positional value of a stack, flattened, for a tolerant comparison.
QList<double> positions(const EditStack &s)
{
    QList<double> v;
    for (const EditScope &l : s.scopes)
        for (const MaskComponent &m : l.components) {
            const QJsonObject o = obj(m.paramsJson);
            for (const char *k : {"x1","y1","x2","y2","cx","cy","rx","ry","angle"})
                if (o.contains(k)) v << o.value(k).toDouble();
            for (const QJsonValue &st : o.value("strokes").toArray())
                for (const QJsonValue &p : st.toObject().value("pts").toArray())
                    v << p.toDouble();
        }
    for (const FillSpot &f : s.spots)
        for (const QJsonValue &p : obj(f.paramsJson).value("pts").toArray()) v << p.toDouble();
    const Geometry &g = s.geometry;
    v << g.cropX << g.cropY << g.cropW << g.cropH;
    for (double q : g.quad) v << q;
    return v;
}

bool samePositions(const EditStack &a, const EditStack &b)
{
    const QList<double> x = positions(a), y = positions(b);
    if (x.size() != y.size()) return false;
    for (int i = 0; i < x.size(); ++i) if (!isNear(x[i], y[i])) return false;
    return true;
}

}  // namespace

class tst_editrotate : public QObject
{
    Q_OBJECT

private slots:
    void pointMapsCorners();
    void linearGradientPointsTurn();
    void radialSwapsRadiiOnQuarterTurnsOnly();
    void beamTurnsAndKeepsWidthAndTaper();
    void lightingTurnsItsLight();
    void strokesTurnAndKeepTheirSettings();
    void segmenterOutlinesTurn();
    void spotTurns();
    void cropCoversTheSameContent();
    void quadIsRelabelled();
    void turnAndInverseRestore();
    void fourQuarterTurnsComeFullCircle();
    void toneOnlyRecipeReportsNothingMoved();
    void notARotationIsANoOp();
    void pixelLayerTurnsWithThePhoto();
};

void tst_editrotate::pointMapsCorners()
{
    // clockwise: TL -> TR -> BR -> BL -> TL
    QCOMPARE(EditRotate::point(0, 0, 90), QPointF(1, 0));
    QCOMPARE(EditRotate::point(1, 0, 90), QPointF(1, 1));
    QCOMPARE(EditRotate::point(1, 1, 90), QPointF(0, 1));
    QCOMPARE(EditRotate::point(0, 1, 90), QPointF(0, 0));
    // counter-clockwise is the inverse
    QCOMPARE(EditRotate::point(1, 0, 270), QPointF(0, 0));
    QCOMPARE(EditRotate::point(0.25, 0.75, 180), QPointF(0.75, 0.25));
}

void tst_editrotate::linearGradientPointsTurn()
{
    const QJsonObject o = obj(EditRotate::maskParams(int(MaskTool::LinearGradient),
        R"({"x1":0.2,"y1":0.1,"x2":0.7,"y2":0.4})", 90));
    QVERIFY(isNear(o.value("x1").toDouble(), 0.9));
    QVERIFY(isNear(o.value("y1").toDouble(), 0.2));
    QVERIFY(isNear(o.value("x2").toDouble(), 0.6));
    QVERIFY(isNear(o.value("y2").toDouble(), 0.7));
}

void tst_editrotate::beamTurnsAndKeepsWidthAndTaper()
{
    /* The spine ends turn like the Linear gradient's; width is a fraction of the short
       side and taper is relative to p1 -> p2, so neither changes. */
    const QJsonObject o = obj(EditRotate::maskParams(int(MaskTool::Beam),
        R"({"x1":0.2,"y1":0.1,"x2":0.7,"y2":0.4,"width":0.15,"taper":-30})", 90));
    QVERIFY(isNear(o.value("x1").toDouble(), 0.9));
    QVERIFY(isNear(o.value("y1").toDouble(), 0.2));
    QVERIFY(isNear(o.value("x2").toDouble(), 0.6));
    QVERIFY(isNear(o.value("y2").toDouble(), 0.7));
    QVERIFY(isNear(o.value("width").toDouble(), 0.15));
    QVERIFY(isNear(o.value("taper").toDouble(), -30));
}

void tst_editrotate::radialSwapsRadiiOnQuarterTurnsOnly()
{
/*
    rx is a fraction of W and ry of H. After a quarter turn W and H swap, and the ellipse
    (a,b) turned 90 degrees is the ellipse (b,a) at the same angle -- so the normalized
    radii simply swap and the angle stays.
*/
    const QString src = R"({"cx":0.3,"cy":0.6,"rx":0.1,"ry":0.25,"angle":30})";
    const QJsonObject q = obj(EditRotate::maskParams(int(MaskTool::RadialGradient), src, 90));
    QVERIFY(isNear(q.value("cx").toDouble(), 0.4));
    QVERIFY(isNear(q.value("cy").toDouble(), 0.3));
    QVERIFY(isNear(q.value("rx").toDouble(), 0.25));
    QVERIFY(isNear(q.value("ry").toDouble(), 0.1));
    QVERIFY(isNear(q.value("angle").toDouble(), 30));

    const QJsonObject h = obj(EditRotate::maskParams(int(MaskTool::RadialGradient), src, 180));
    QVERIFY(isNear(h.value("rx").toDouble(), 0.1));
    QVERIFY(isNear(h.value("ry").toDouble(), 0.25));
}

/* The mask itself turned with its light is tst_lightmask's; this is the stored form. */
void tst_editrotate::lightingTurnsItsLight()
{
    const int tool = int(MaskTool::Lighting);
    const QString json = R"({"az":-135,"el":30,"spread":40,"ambient":5})";
    const QJsonObject right = obj(EditRotate::maskParams(tool, json, 90));
    QCOMPARE(right.value("az").toDouble(), -45.0);          // upper left -> upper right
    QCOMPARE(right.value("el").toDouble(), 30.0);
    QCOMPARE(right.value("spread").toDouble(), 40.0);
    QCOMPARE(right.value("ambient").toDouble(), 5.0);
    QCOMPARE(obj(EditRotate::maskParams(tool, json, 270)).value("az").toDouble(), 135.0);
    QCOMPARE(obj(EditRotate::maskParams(tool, json, 180)).value("az").toDouble(), 45.0);
    /* No az stored is the default light, which has to turn as well. */
    QCOMPARE(obj(EditRotate::maskParams(tool, "{}", 90)).value("az").toDouble(), -45.0);
}

void tst_editrotate::strokesTurnAndKeepTheirSettings()
{
    const QString src =
        R"({"size":20,"flow":80,"autoMask":true,"strokes":[{"size":15,"erase":true,"pts":[0.1,0.2,0.3,0.4]}]})";
    for (int tool : {int(MaskTool::Brush), int(MaskTool::Object),
                     int(MaskTool::RefineBrush),
                     int(MaskTool::Sky)}) {         // Sky: its Paint missed sky strokes
        const QJsonObject o = obj(EditRotate::maskParams(tool, src, 270));
        QCOMPARE(o.value("size").toInt(), 20);
        QCOMPARE(o.value("flow").toInt(), 80);
        QCOMPARE(o.value("autoMask").toBool(), true);
        const QJsonObject st = o.value("strokes").toArray().at(0).toObject();
        QCOMPARE(st.value("size").toInt(), 15);         // % of the long edge: unchanged
        QCOMPARE(st.value("erase").toBool(), true);
        const QJsonArray p = st.value("pts").toArray();
        QVERIFY(isNear(p.at(0).toDouble(), 0.2));         // (0.1,0.2) -> (0.2, 0.9)
        QVERIFY(isNear(p.at(1).toDouble(), 0.9));
        QVERIFY(isNear(p.at(2).toDouble(), 0.4));         // (0.3,0.4) -> (0.4, 0.7)
        QVERIFY(isNear(p.at(3).toDouble(), 0.7));
    }
}

void tst_editrotate::segmenterOutlinesTurn()
{
    /* Two selected segments, the second with a hole: every ring of every segment turns,
       and nothing is added, dropped or reordered. */
    const QString src =
        R"({"segments":[{"rings":[[0.1,0.2,0.3,0.2,0.3,0.4]]},)"
        R"({"rings":[[0.5,0.5,0.9,0.5,0.9,0.9],[0.6,0.6,0.7,0.6,0.7,0.7]]}]})";
    const QJsonArray segs =
        obj(EditRotate::maskParams(int(MaskTool::Segmenter), src, 90)).value("segments").toArray();
    QCOMPARE(segs.size(), 2);
    const QJsonArray r0 = segs.at(0).toObject().value("rings").toArray();
    QCOMPARE(r0.size(), 1);
    const QJsonArray p = r0.at(0).toArray();
    QCOMPARE(p.size(), 6);
    QVERIFY(isNear(p.at(0).toDouble(), 0.8));             // (0.1,0.2) -> (0.8, 0.1)
    QVERIFY(isNear(p.at(1).toDouble(), 0.1));
    QVERIFY(isNear(p.at(4).toDouble(), 0.6));             // (0.3,0.4) -> (0.6, 0.3)
    QVERIFY(isNear(p.at(5).toDouble(), 0.3));
    const QJsonArray r1 = segs.at(1).toObject().value("rings").toArray();
    QCOMPARE(r1.size(), 2);
    const QJsonArray hole = r1.at(1).toArray();
    QVERIFY(isNear(hole.at(0).toDouble(), 0.4));          // (0.6,0.6) -> (0.4, 0.6)
    QVERIFY(isNear(hole.at(1).toDouble(), 0.6));
    /* A quarter turn there and back is the identity. */
    const QString back = EditRotate::maskParams(int(MaskTool::Segmenter),
        EditRotate::maskParams(int(MaskTool::Segmenter), src, 90), 270);
    const QJsonArray b = obj(back).value("segments").toArray().at(1).toObject()
                             .value("rings").toArray().at(1).toArray();
    QVERIFY(isNear(b.at(0).toDouble(), 0.6));
    QVERIFY(isNear(b.at(1).toDouble(), 0.6));
}

void tst_editrotate::spotTurns()
{
    const QJsonObject o = obj(EditRotate::spotParams(
        R"({"size":0.05,"kind":"fill","pts":[0.8,0.9],"strokes":[{"size":0.1,"pts":[0.5,0.25]}]})",
        180));
    QVERIFY(isNear(o.value("pts").toArray().at(0).toDouble(), 0.2));
    QVERIFY(isNear(o.value("pts").toArray().at(1).toDouble(), 0.1));
    const QJsonArray sp = o.value("strokes").toArray().at(0).toObject().value("pts").toArray();
    QVERIFY(isNear(sp.at(0).toDouble(), 0.5));
    QVERIFY(isNear(sp.at(1).toDouble(), 0.75));
    QCOMPARE(o.value("kind").toString(), QString("fill"));
    QVERIFY(isNear(o.value("size").toDouble(), 0.05));
}

void tst_editrotate::cropCoversTheSameContent()
{
/*
    The rotated crop rectangle must be exactly the image of the old one: its four corners
    are the old corners, turned.
*/
    for (int deg : {90, 180, 270}) {
        Geometry g;
        g.cropX = 0.1; g.cropY = 0.2; g.cropW = 0.3; g.cropH = 0.4;
        const Geometry before = g;
        EditRotate::geometry(g, deg);
        const QRectF after(g.cropX, g.cropY, g.cropW, g.cropH);
        for (const QPointF &c : {QPointF(before.cropX, before.cropY),
                                 QPointF(before.cropX + before.cropW, before.cropY),
                                 QPointF(before.cropX, before.cropY + before.cropH),
                                 QPointF(before.cropX + before.cropW,
                                         before.cropY + before.cropH)}) {
            const QPointF t = EditRotate::point(c.x(), c.y(), deg);
            const bool onCorner =
                (isNear(t.x(), after.left()) || isNear(t.x(), after.left() + after.width()))
                && (isNear(t.y(), after.top()) || isNear(t.y(), after.top() + after.height()));
            QVERIFY2(onCorner, qPrintable(QString("deg %1").arg(deg)));
        }
    }
}

void tst_editrotate::quadIsRelabelled()
{
/*
    TL,TR,BR,BL order must still mean top-left first after the turn, or the warp would
    flip or twist the picture.
*/
    Geometry g;
    const double q[8] = {0.05,0.1, 0.9,0.02, 0.95,0.9, 0.1,0.97};
    for (int i = 0; i < 8; ++i) g.quad[i] = q[i];
    EditRotate::geometry(g, 90);
    // clockwise: the old BL (0.1,0.97) is the new TL
    const QPointF tl = EditRotate::point(0.1, 0.97, 90);
    QVERIFY(isNear(g.quad[0], tl.x()) && isNear(g.quad[1], tl.y()));
    // and it really is the top-left-most corner
    QVERIFY(g.quad[0] < 0.5 && g.quad[1] < 0.5);
    QVERIFY(g.quad[2] > 0.5 && g.quad[3] < 0.5);    // TR
    QVERIFY(g.quad[4] > 0.5 && g.quad[5] > 0.5);    // BR
    QVERIFY(g.quad[6] < 0.5 && g.quad[7] > 0.5);    // BL
}

void tst_editrotate::turnAndInverseRestore()
{
    EditStack s = sample();
    const EditStack original = s;
    QVERIFY(EditRotate::stack(s, 90));
    QVERIFY(!samePositions(s, original));
    EditRotate::stack(s, 270);
    QVERIFY(samePositions(s, original));
    EditRotate::stack(s, 180);
    EditRotate::stack(s, 180);
    QVERIFY(samePositions(s, original));
}

void tst_editrotate::fourQuarterTurnsComeFullCircle()
{
    EditStack s = sample();
    const EditStack original = s;
    for (int i = 0; i < 4; ++i) EditRotate::stack(s, 90);
    QVERIFY(samePositions(s, original));
}

void tst_editrotate::toneOnlyRecipeReportsNothingMoved()
{
/*
    A recipe of tone and color has nothing positional -- but its developed previews are
    still stale, which is why DevelopProperties::rotateImageEdits drops them regardless
    of this result.
*/
    EditStack s;
    s.scopes.append(EditScope());
    s.scopes[0].params.exposure = 0.5f;
    QVERIFY(!EditRotate::stack(s, 90));
    QVERIFY(s.geometry.cropIsIdentity());
}

void tst_editrotate::notARotationIsANoOp()
{
    EditStack s = sample();
    const EditStack original = s;
    QVERIFY(!EditRotate::stack(s, 45));
    QVERIFY(!EditRotate::stack(s, 0));
    QVERIFY(samePositions(s, original));
    QCOMPARE(EditRotate::maskParams(int(MaskTool::Brush), "not json", 90), QString("not json"));
}

/* A layer's centre follows its content and it turns by the same angle; its size is a
   fraction of the long edge, and its brush strokes are its own, so neither changes. */
void tst_editrotate::pixelLayerTurnsWithThePhoto()
{
    EditStack s;
    s.scopes = {EditScope(), EditScope()};
    EditScope &l = s.scopes[1];
    l.kind = int(LayerKind::Pixel);
    l.pixels.asset = "a";
    l.pixels.w = 40;
    l.pixels.h = 20;
    l.pixels.cx = 0.2;
    l.pixels.cy = 0.3;
    l.pixels.size = 0.4;
    l.pixels.rotation = 170.0;
    l.pixels.strokes = R"({"strokes":[{"do":"erase","size":15,"pts":[0.1,0.2]}]})";
    const PixelContent before = l.pixels;

    QVERIFY(EditRotate::stack(s, 90));
    QVERIFY(isNear(l.pixels.cx, 0.7));
    QVERIFY(isNear(l.pixels.cy, 0.2));
    QVERIFY(isNear(l.pixels.rotation, -100.0));           // 260, wrapped
    QCOMPARE(l.pixels.size, before.size);
    QCOMPARE(l.pixels.strokes, before.strokes);
    EditRotate::stack(s, 270);
    QVERIFY(isNear(l.pixels.cx, before.cx));
    QVERIFY(isNear(l.pixels.cy, before.cy));
    QVERIFY(isNear(l.pixels.rotation, before.rotation));

    /* Text and shapes are placed on the layer, so they turn with it. */
    l.pixels.asset.clear();
    l.pixels.drawing = R"({"type":"line","from":[0.1,0.2],"to":[0.5,0.4]})";
    const QString drawing = l.pixels.drawing;
    QVERIFY(EditRotate::stack(s, 90));
    QVERIFY(isNear(l.pixels.rotation, -100.0));
    QCOMPARE(l.pixels.drawing, drawing);
}

QTEST_MAIN(tst_editrotate)
#include "tst_editrotate.moc"
