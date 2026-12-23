/*
    WHERE A PASTED LAYER GOES (Develop/Layers/layermatch.h): a piece cut from a photo has
    to be found on it again, to the pixel when it was not resized, and a piece of another
    photo has to be turned away rather than put somewhere plausible.
*/

#include <QtTest>
#include <QImage>
#include <QPainter>
#include <QRandomGenerator>
#include <cmath>

#include "Develop/Layers/layermatch.h"

namespace {

/* A photo with plenty to find: overlapping shapes at every size, seeded. */
QImage makeScene(int w, int h, quint32 seed)
{
    QImage img(w, h, QImage::Format_RGBA8888);
    img.fill(QColor(118, 122, 126));
    QRandomGenerator rng(seed);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 1500; ++i) {
        const double r = 4.0 + 46.0 * std::pow(rng.generateDouble(), 2.0);
        const QPointF at(rng.bounded(w), rng.bounded(h));
        p.save();
        p.translate(at);
        p.rotate(rng.bounded(360));
        p.setBrush(QColor(rng.bounded(256), rng.bounded(256), rng.bounded(256)));
        if (rng.bounded(2)) p.drawRect(QRectF(-r, -r * 0.6, 2 * r, 1.2 * r));
        else p.drawEllipse(QRectF(-r, -r * 0.7, 2 * r, 1.4 * r));
        p.restore();
    }
    return img;
}

/* The piece at r, with the soft round edge of a feathered selection. */
QImage feathered(const QImage &photo, const QRect &r)
{
    QImage out = photo.copy(r).convertToFormat(QImage::Format_RGBA8888);
    const double cx = out.width() * 0.5, cy = out.height() * 0.5;
    for (int y = 0; y < out.height(); ++y) {
        uchar *p = out.scanLine(y);
        for (int x = 0; x < out.width(); ++x) {
            const double d = std::hypot((x + 0.5 - cx) / cx, (y + 0.5 - cy) / cy);
            p[x * 4 + 3] = uchar(255 * std::clamp((1.0 - d) / 0.08, 0.0, 1.0));
        }
    }
    return out;
}

} // namespace

class TstLayerMatch : public QObject
{
    Q_OBJECT

private slots:
    void samePhotoLandsInRegister();
    void findsItOnASmallerPhoto();
    void scaledAndTurned();
    void anotherPhotoIsRefused();
    void aFlatLayerIsRefused();
    void refineCorrectsAFewPixels();
    void solidSquareAvoidsTheEdge();
};

void TstLayerMatch::samePhotoLandsInRegister()
{
    const QImage photo = makeScene(1600, 1100, 7);
    const QRect cut(431, 277, 520, 460);
    const LayerMatch::Result r = LayerMatch::Find(feathered(photo, cut), photo, photo.size());
    QVERIFY2(r.ok, qPrintable(QString("%1 of %2").arg(r.inliers).arg(r.matches)));
    QVERIFY(r.oneToOne);
    QCOMPARE(r.scale, 1.0);
    QCOMPARE(r.rotation, 0.0);
    QVERIFY(std::hypot(r.topLeft.x() - cut.x(), r.topLeft.y() - cut.y()) < 1.0);
}

void TstLayerMatch::findsItOnASmallerPhoto()
{
    /* The photo is searched on a reduced copy; the answer is in full-size pixels. */
    const QImage photo = makeScene(2400, 1600, 11);
    const QImage half = photo.scaled(1200, 800, Qt::IgnoreAspectRatio,
                                     Qt::SmoothTransformation);
    const QRect cut(903, 515, 760, 640);
    const QImage layer = feathered(photo, cut);
    const LayerMatch::Result r = LayerMatch::Find(layer, half, photo.size());
    QVERIFY(r.ok);
    QVERIFY2(r.oneToOne, qPrintable(QString("scale %1 rotation %2 at %3,%4")
                                    .arg(r.scale).arg(r.rotation)
                                    .arg(r.topLeft.x()).arg(r.topLeft.y())));
    const QRect sq = LayerMatch::SolidSquare(layer, 256).translated(cut.topLeft())
                         .adjusted(-8, -8, 8, 8);
    QCOMPARE(LayerMatch::Refine(layer, photo.copy(sq), sq.topLeft(), r.topLeft),
             cut.topLeft());
}

void TstLayerMatch::scaledAndTurned()
{
    const QImage photo = makeScene(1600, 1100, 23);
    const QRect cut(500, 300, 560, 480);
    /* The layer was made smaller and turned 20 degrees clockwise, so on the photo it has
       to be made larger and turned back. */
    const double shrink = 0.8, turned = 20.0;
    const QImage layer = photo.copy(cut)
        .transformed(QTransform().rotate(turned).scale(shrink, shrink),
                     Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBA8888);
    const LayerMatch::Result r = LayerMatch::Find(layer, photo, photo.size());
    QVERIFY(r.ok);
    QVERIFY(!r.oneToOne);
    QVERIFY2(std::abs(r.scale - 1.0 / shrink) < 0.02, qPrintable(QString::number(r.scale)));
    QVERIFY2(std::abs(r.rotation + turned) < 0.7,
             qPrintable(QString::number(r.rotation)));
    const QPointF mid(cut.x() + cut.width() * 0.5, cut.y() + cut.height() * 0.5);
    QVERIFY(std::hypot(r.center.x() - mid.x(), r.center.y() - mid.y()) < 3.0);
}

void TstLayerMatch::anotherPhotoIsRefused()
{
    const QImage photo = makeScene(1600, 1100, 7);
    const QImage other = makeScene(1600, 1100, 90210);
    QVERIFY(!LayerMatch::Find(feathered(other, QRect(400, 300, 520, 460)), photo,
                              photo.size()).ok);
}

void TstLayerMatch::aFlatLayerIsRefused()
{
    QImage flat(300, 300, QImage::Format_RGBA8888);
    flat.fill(QColor(40, 90, 160));
    const QImage photo = makeScene(1600, 1100, 7);
    QVERIFY(!LayerMatch::Find(flat, photo, photo.size()).ok);
    QVERIFY(!LayerMatch::Find(QImage(), photo, photo.size()).ok);
}

void TstLayerMatch::refineCorrectsAFewPixels()
{
    const QImage photo = makeScene(900, 700, 5);
    const QRect cut(210, 160, 300, 260);
    const QImage layer = feathered(photo, cut);
    const QRect at(260, 200, 160, 160);
    QCOMPARE(LayerMatch::Refine(layer, photo.copy(at), at.topLeft(),
                                QPointF(cut.x() + 2.4, cut.y() - 3.1)), cut.topLeft());
    /* Nothing to go by: the guess stands. */
    QCOMPARE(LayerMatch::Refine(layer, QImage(), QPoint(), QPointF(9.6, 3.2)), QPoint(10, 3));
}

void TstLayerMatch::solidSquareAvoidsTheEdge()
{
    QImage layer(400, 300, QImage::Format_RGBA8888);
    layer.fill(Qt::transparent);
    QPainter(&layer).fillRect(QRect(240, 40, 140, 140), Qt::red);
    const QRect r = LayerMatch::SolidSquare(layer, 96);
    QVERIFY2(QRect(240, 40, 140, 140).contains(r), "the square is partly empty");
}

QTEST_MAIN(TstLayerMatch)
#include "tst_layermatch.moc"
