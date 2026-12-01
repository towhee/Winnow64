/*
    The greycard trial machinery (Develop/greycard.h) for the trials still pending: the
    master switch, the Rory-only gate, the render-key part and the headless tools'
    arguments. Retired with greycard.h.
*/

#include <QtTest>

#include "Develop/greycard.h"

class TstGreycardTrials : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void offMeansAbsent();
    void toolArgs();

private:
    bool savedRory = false;
    G::Greycard savedGreycard;
};

void TstGreycardTrials::init()
{
    savedRory = G::isRory;
    savedGreycard = G::greycard;
}

void TstGreycardTrials::cleanup()
{
    G::isRory = savedRory;
    G::greycard = savedGreycard;
}

void TstGreycardTrials::offMeansAbsent()
{
    /* Enabled in settings, but not the Rory build: nothing. */
    G::isRory = false;
    G::greycard.enabled = true;
    QVERIFY(!G::greycard.active());
    QVERIFY(G::greycard.key().isEmpty());

    /* The Rory build, master switch off: nothing. */
    G::isRory = true;
    G::greycard.enabled = false;
    QVERIFY(!G::greycard.active());
    QVERIFY(G::greycard.key().isEmpty());

    /* On: a key part. */
    G::greycard.enabled = true;
    QVERIFY(G::greycard.active());
    QVERIFY(!G::greycard.key().isEmpty());
}

void TstGreycardTrials::toolArgs()
{
    /* The headless tools are not the Rory build: greycard=1 is their opt-in. */
    G::isRory = false;
    G::Greycard g;
    QString err;
    QCOMPARE(G::parseToolArg(g, "exposure", "1", err), 0);
    QVERIFY(!g.active());

    QCOMPARE(G::parseToolArg(g, "greycard", "1", err), 1);
    QVERIFY(g.active());
    QVERIFY(!g.trialsOn());             // no badge, no trial UI: not the app

    /* Adopted trials are gone: their keys are unknown now (C1-C6, A1-A3, then F1 and
       F5; the decode is --dumpworking quality=faster|better). */
    for (const char *k : {"gc.sc", "gc.gamut", "gc.greyedge", "gc.hl", "gc.hlfill",
                          "gc.hl2", "gc.hlff", "gc.dm", "gc.dn", "gc.compare", "gc.vig",
                          "gc.proof16"}) {
        QCOMPARE(G::parseToolArg(g, k, "1", err), -1);
        QVERIFY(err.contains(k));
    }
    QCOMPARE(G::parseToolArg(g, "gc.nosuch", "1", err), -1);

    QCOMPARE(G::parseToolArg(g, "greycard", "yes", err), -1);
    QCOMPARE(G::parseToolArg(g, "greycard", "0", err), 1);
    QVERIFY(!g.active());
}

QTEST_GUILESS_MAIN(TstGreycardTrials)
#include "tst_greycardtrials.moc"
