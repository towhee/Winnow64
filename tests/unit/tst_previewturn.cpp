/*
    PreviewTurn -- previews Nikon Capture already turned (Metadata/previewturn.h). Pins
    the NikonCaptureData walk that finds the Rotation, and the orientation arithmetic:
    the total orientation a raw decode applies, the rest of it a preview applies, and
    the file's own EXIF value a Lightroom sidecar repeats.
*/
#include <QtTest>
#include "Metadata/previewturn.h"

class TestPreviewTurn : public QObject
{
    Q_OBJECT

private slots:
    void findsTheRotationRecord();
    void noRotationIsZero();
    void truncatedDataIsZero();
    void turnedAddsClockwise();
    void previewGetsTheRest();
    void mirroredIsLeftAlone();

private:
    // one record: a GUID whose first 4 bytes are the tag, 2 bytes, size, data
    static QByteArray record(quint32 tag, const QByteArray &data)
    {
        QByteArray r(22, '\0');
        for (int i = 0; i < 4; ++i) r[i] = char((tag >> (8 * i)) & 0xff);
        const quint32 size = quint32(data.size()) + 4;
        for (int i = 0; i < 4; ++i) r[18 + i] = char((size >> (8 * i)) & 0xff);
        return r + data;
    }
    static QByteArray captureData(int rotation)
    {
        QByteArray inner;
        inner += record(0x76a43200, QByteArray(1, '\1'));
        inner += record(0x007ddc9d, QByteArray(583, '\4'));        // a large edit block
        inner += record(0x76a43206, QByteArray(1, '\0'));          // FlipHorizontal
        if (rotation >= 0) {
            QByteArray r(2, '\0');
            r[0] = char(rotation & 0xff);
            r[1] = char(rotation >> 8);
            inner += record(0x76a43207, r);
        }
        inner += record(0x7e085351, QByteArray(1, '\0'));
        return record(0x7a86a940, inner);                          // the container
    }
};

void TestPreviewTurn::findsTheRotationRecord()
{
    QCOMPARE(PreviewTurn::nikonCaptureRotation(captureData(270)), 270);
    QCOMPARE(PreviewTurn::nikonCaptureRotation(captureData(90)), 90);
    QCOMPARE(PreviewTurn::nikonCaptureRotation(captureData(180)), 180);
}

void TestPreviewTurn::noRotationIsZero()
{
    QCOMPARE(PreviewTurn::nikonCaptureRotation(captureData(-1)), 0);
    QCOMPARE(PreviewTurn::nikonCaptureRotation(captureData(0)), 0);
    QCOMPARE(PreviewTurn::nikonCaptureRotation(captureData(45)), 0);  // not a turn
    QCOMPARE(PreviewTurn::nikonCaptureRotation(QByteArray()), 0);
}

void TestPreviewTurn::truncatedDataIsZero()
{
    const QByteArray d = captureData(270);
    // cut inside the large block: the walk stops instead of reading past the end
    QCOMPARE(PreviewTurn::nikonCaptureRotation(d.left(300)), 0);
    QByteArray zero = d;
    zero[22 + 18] = zero[22 + 19] = zero[22 + 20] = zero[22 + 21] = '\0';  // size 0
    QCOMPARE(PreviewTurn::nikonCaptureRotation(zero), 0);
}

void TestPreviewTurn::turnedAddsClockwise()
{
    QCOMPARE(PreviewTurn::turned(1, 270), 8);
    QCOMPARE(PreviewTurn::turned(0, 90), 6);
    QCOMPARE(PreviewTurn::turned(6, 90), 3);
    QCOMPARE(PreviewTurn::turned(8, 90), 1);
    QCOMPARE(PreviewTurn::turned(3, 0), 3);
    QCOMPARE(PreviewTurn::turned(0, 0), 0);
}

void TestPreviewTurn::previewGetsTheRest()
{
    // 20040801_0017.NEF: EXIF 1, Nikon Capture 270 -> total 8, preview needs nothing
    QCOMPARE(PreviewTurn::forPreview(8, 270), 1);
    // turned once more by the user: total 1 -> preview turns back 90
    QCOMPARE(PreviewTurn::forPreview(1, 270), 6);
    QCOMPARE(PreviewTurn::forPreview(6, 0), 6);
    // the file's own EXIF value, which a Lightroom sidecar repeats
    QCOMPARE(PreviewTurn::fileOrientation(8, 270), 1);
    QCOMPARE(PreviewTurn::fileOrientation(3, 90), 6);
}

void TestPreviewTurn::mirroredIsLeftAlone()
{
    for (int o : {2, 4, 5, 7}) {
        QCOMPARE(PreviewTurn::turned(o, 90), o);
        QCOMPARE(PreviewTurn::forPreview(o, 270), o);
    }
}

QTEST_APPLESS_MAIN(TestPreviewTurn)
#include "tst_previewturn.moc"
