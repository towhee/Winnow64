#include <QtTest>
#include <QTemporaryDir>
#include <QFile>

#include "Metadata/stacks.h"
#include "Metadata/xmp.h"
#include "Utilities/fileops.h"

/*
    STACKS -- THE STORAGE CONTRACT. See Metadata/stacks.h.

    A stack lives in each member's sidecar as winnow:Stack="<id>:<pos>". What must hold:

      o The attribute string round-trips, and anything malformed reads as no stack.
      o A write leaves the rest of the sidecar -- recipe, rating, keywords -- as it was.
      o A write creates the sidecar when there is none; leaving a stack does not.
      o Leaving a stack removes the attribute.
      o A version key is refused as a source path.
*/

static const char *kSidecar =
    "<?xpacket begin=\"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
    "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"Test\">\n"
    " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
    "  <rdf:Description rdf:about=\"\"\n"
    "    xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n"
    "    xmlns:winnow=\"http://winnow.ca/1.0/\"\n"
    "    xmlns:dc=\"http://purl.org/dc/elements/1.1/\"\n"
    "   xmp:Rating=\"3\"\n"
    "   winnow:Develop=\"MASTERBLOB\">\n"
    "   <dc:subject>\n"
    "    <rdf:Bag>\n"
    "     <rdf:li>heron</rdf:li>\n"
    "    </rdf:Bag>\n"
    "   </dc:subject>\n"
    "  </rdf:Description>\n"
    " </rdf:RDF>\n"
    "</x:xmpmeta>\n"
    "<?xpacket end=\"w\"?>\n";

class tst_stacks : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void refRoundTrips();
    void malformedReadsAsNoStack();
    void newIdsDiffer();
    void writeKeepsTheRestOfTheSidecar();
    void writeCreatesASidecarWhenThereIsNone();
    void leavingWithoutASidecarWritesNothing();
    void leavingRemovesTheAttribute();
    void aVersionKeyIsRefused();

private:
    QTemporaryDir dir;
    QString image;
    QString sidecar;
    QString readSidecar() const;
};

void tst_stacks::init()
{
    QVERIFY(dir.isValid());
    static int n = 0;
    image = dir.filePath(QString("IMG_%1.NEF").arg(++n));
    sidecar = dir.filePath(QString("IMG_%1.xmp").arg(n));
    QFile img(image);
    QVERIFY(img.open(QIODevice::WriteOnly));
    img.write("not really a raw");
    img.close();
    QFile sc(sidecar);
    QVERIFY(sc.open(QIODevice::WriteOnly));
    sc.write(kSidecar);
    sc.close();
    QCOMPARE(FileOps::sidecarPath(image), sidecar);
}

QString tst_stacks::readSidecar() const
{
    QFile f(sidecar);
    if (!f.open(QIODevice::ReadOnly)) return QString();
    // the writer pretty-prints attributes as  name = "value"
    return QString::fromUtf8(f.readAll()).replace(" = \"", "=\"");
}

void tst_stacks::refRoundTrips()
{
    const StackRef r{"00c0ffee12345678", 7};
    QCOMPARE(r.toString(), QString("00c0ffee12345678:7"));
    QCOMPARE(StackRef::fromString(r.toString()), r);
    QCOMPARE(StackRef().toString(), QString());
    QVERIFY(!StackRef::fromString(QString()).isValid());
}

void tst_stacks::malformedReadsAsNoStack()
{
    for (const char *s : {"abc", ":3", "abc:", "abc:-1", "abc:x", "a b:1", "a/b:2"})
        QVERIFY2(!StackRef::fromString(s).isValid(), s);
}

void tst_stacks::newIdsDiffer()
{
    const QString a = StackRef::newId();
    QCOMPARE(a.size(), 16);
    QVERIFY(a != StackRef::newId());
    QVERIFY(StackRef::fromString(a + ":0").isValid());
}

void tst_stacks::writeKeepsTheRestOfTheSidecar()
{
    QVERIFY(Stacks::write(image, StackRef{"00c0ffee12345678", 2}));
    const QString text = readSidecar();
    QVERIFY(text.contains("winnow:Stack=\"00c0ffee12345678:2\""));
    QVERIFY(text.contains("winnow:Develop=\"MASTERBLOB\""));
    QVERIFY(text.contains("xmp:Rating=\"3\""));
    QVERIFY(text.contains("heron"));
    QCOMPARE(Stacks::read(image), (StackRef{"00c0ffee12345678", 2}));
}

void tst_stacks::writeCreatesASidecarWhenThereIsNone()
{
    QVERIFY(QFile::remove(sidecar));
    QVERIFY(Stacks::write(image, StackRef{"0000000000000001", 0}));
    QVERIFY(QFile::exists(sidecar));
    QCOMPARE(Stacks::read(image).id, QString("0000000000000001"));
}

void tst_stacks::leavingWithoutASidecarWritesNothing()
{
    QVERIFY(QFile::remove(sidecar));
    QVERIFY(Stacks::write(image, StackRef()));
    QVERIFY(!QFile::exists(sidecar));
}

void tst_stacks::leavingRemovesTheAttribute()
{
    QVERIFY(Stacks::write(image, StackRef{"00c0ffee12345678", 0}));
    QVERIFY(Stacks::write(image, StackRef()));
    QVERIFY(!readSidecar().contains("winnow:Stack"));
    QVERIFY(!Stacks::read(image).isValid());
    QVERIFY(readSidecar().contains("winnow:Develop=\"MASTERBLOB\""));
}

void tst_stacks::aVersionKeyIsRefused()
{
    QVERIFY(!Stacks::write(image + "/#v1", StackRef{"00c0ffee12345678", 0}));
    QVERIFY(!readSidecar().contains("winnow:Stack"));
}

QTEST_GUILESS_MAIN(tst_stacks)
#include "tst_stacks.moc"
