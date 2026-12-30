// Unit tests for Utilities/helpcontents.h and the help pages in Docs/: every page is in
// the Contents (Docs/winnowhelp.html), the links made from it lead somewhere, and All
// help finds things.

#include <QtTest>
#include "Utilities/helpcontents.h"

class TstHelpDocs : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void everyPageIsInContentsOnce();
    void contentsPagesExistAndAreInQrc();
    void nextAndPreviousVisitEveryPage();
    void parents();
    void pathAndFooter();
    void pageOutsideContentsLinksToIt();
    void contentsAnchorsAndHighlight();
    void everyLinkLeadsToAPage();
    void searchFindsAndRanks();
    void searchReadsVisibleText();
private:
    QString footOf(const QString &name) const;
    QString rowOf(const QString &name, const QString &title) const;
    QString docs;
    HelpContents::Contents c;
};

/* Docs/ files that are deliberately NOT in the Contents: the page template, the Contents
   itself, the orphan listed in Documentation.md 20.6, and the Refine Brush page,
   withdrawn from the menu until a future release (still opened by the [?] on a Refine
   Brush made earlier). */
static const QStringList excluded = {"_template", "winnowhelp", "versions",
                                     "developrefinebrushhelp"};

void TstHelpDocs::initTestCase()
{
    docs = QString(WINNOW_SOURCE_DIR) + "/Docs";
    c = HelpContents::contentsOf(docs);
    QVERIFY(c.topics.size() > 40);
    QCOMPARE(c.groups.first(), QString("Getting started"));
    QCOMPARE(c.topics.first().name, QString("overviewhelp"));
    for (const auto &t : c.topics) QVERIFY2(!t.label.isEmpty(), qPrintable(t.name));
}

// The links at the foot of a page, as the reader gets them.
QString TstHelpDocs::footOf(const QString &name) const
{
    const QString html = HelpContents::decorate(HelpContents::readPage(docs, name),
                                                name, c);
    return html.mid(html.lastIndexOf("<hr class=\"chapterrule\">"));
}

// Where the "Next", "Previous", "Up" or "Contents" link of a page goes; empty if none.
QString TstHelpDocs::rowOf(const QString &name, const QString &title) const
{
    const QRegularExpression re("<b>" + title + ":</b> <a href=\"([^\"]*)\"");
    return re.match(footOf(name)).captured(1);
}

void TstHelpDocs::everyPageIsInContentsOnce()
{
    const QStringList files = QDir(docs).entryList({"*.html"}, QDir::Files);
    for (const QString &file : files) {
        const QString name = QFileInfo(file).completeBaseName();
        if (excluded.contains(name)) continue;
        int n = 0;
        for (const auto &t : c.topics) if (t.name == name) ++n;
        QVERIFY2(n == 1, qPrintable(file + QString(" is in winnowhelp.html's Contents "
                 "%1 times, not once: add <li><a href=\"%2\">...</a></li>")
                 .arg(n).arg(file)));
    }
}

void TstHelpDocs::contentsPagesExistAndAreInQrc()
{
    QFile q(QString(WINNOW_SOURCE_DIR) + "/winnow.qrc");
    QVERIFY(q.open(QIODevice::ReadOnly));
    const QString qrc = QString::fromUtf8(q.readAll());
    QVERIFY(qrc.contains("<file>Docs/winnowhelp.html</file>"));
    for (const auto &t : c.topics) {
        QVERIFY2(QFileInfo::exists(docs + "/" + t.name + ".html"), qPrintable(t.name));
        QVERIFY2(qrc.contains("<file>Docs/" + t.name + ".html</file>"),
                 qPrintable(t.name + ".html is not listed in winnow.qrc"));
    }
}

void TstHelpDocs::nextAndPreviousVisitEveryPage()
{
    QStringList order;
    for (const auto &t : c.topics) order << t.name + ".html";

    QStringList seen;
    QString at = "overviewhelp.html";
    while (!at.isEmpty() && seen.size() <= order.size()) {
        seen << at;
        at = rowOf(at.chopped(5), "Next");
    }
    QCOMPARE(seen, order);

    QStringList back;
    at = order.last();
    while (!at.isEmpty() && back.size() <= order.size()) {
        back.prepend(at);
        at = rowOf(at.chopped(5), "Previous");
    }
    QCOMPARE(back, order);
}

void TstHelpDocs::parents()
{
    QCOMPARE(rowOf("developbasichelp", "Up"), QString("develophelp.html"));
    QCOMPARE(rowOf("developlightinghelp", "Up"), QString("developsubmaskshelp.html"));
    QCOMPARE(rowOf("developsubmaskshelp", "Up"), QString("developeditshelp.html"));
    QCOMPARE(rowOf("developrawhelp", "Up"), QString("develophelp.html"));
    QCOMPARE(rowOf("ingestautopath", "Up"), QString("ingesthelp.html"));
    QCOMPARE(rowOf("collectionshelp", "Up"), QString("winnowhelp.html#group_browsing"));
}

void TstHelpDocs::pathAndFooter()
{
    const QString html = HelpContents::decorate(
        HelpContents::readPage(docs, "developlightinghelp"), "developlightinghelp", c);
    const QRegularExpression path("<body>\\s*<p class=\"helppath\">(.*)</p>");
    QCOMPARE(HelpContents::plainText(path.match(html).captured(1)),
             QString("Winnow Help > Develop > Develop Module > Layers > Submasks > "
                     "Lighting"));
    QCOMPARE(rowOf("developlightinghelp", "Contents"),
             QString("winnowhelp.html#developlightinghelp"));
    QVERIFY(!footOf("developlightinghelp").contains("Topics in this section"));

    // direct children only
    const QString foot = footOf("developeditshelp");
    QCOMPARE(foot.count("<li>"), 3);
    QVERIFY(foot.contains("<li><a href=\"developsubmaskshelp.html\">"));
    QCOMPARE(html.count("</body>"), 1);
}

void TstHelpDocs::pageOutsideContentsLinksToIt()
{
    const QString foot = footOf("developrefinebrushhelp");
    QCOMPARE(rowOf("developrefinebrushhelp", "Contents"), QString("winnowhelp.html"));
    QVERIFY(!foot.contains("Next:") && !foot.contains("Up:"));
}

void TstHelpDocs::contentsAnchorsAndHighlight()
{
    const QString page = HelpContents::readPage(docs, "winnowhelp");
    const QString html = HelpContents::decorate(page, "winnowhelp", c, "developlenshelp");
    for (const auto &t : c.topics)
        QCOMPARE(html.count("<a name=\"" + t.name + "\" href="), 1);
    for (const QString &g : c.groups)
        QCOMPARE(html.count("<a name=\"" + HelpContents::groupAnchor(g) + "\">"), 1);
    QCOMPARE(html.count("class=\"here\""), 1);
    QVERIFY(html.contains("<span class=\"here\">Lens</span>"));
    QCOMPARE(rowOf("winnowhelp", "Next"), QString("overviewhelp.html"));
}

/* Every link in every page as written: a file name leads to a page that exists, and a
   "#name" to an anchor on the same page. */
void TstHelpDocs::everyLinkLeadsToAPage()
{
    const QRegularExpression re("<a\\s[^>]*href\\s*=\\s*\"([^\"]*)\"");
    const QStringList files = QDir(docs).entryList({"*.html"}, QDir::Files);
    for (const QString &file : files) {
        if (file == "versions.html") continue;              // orphan, not shown
        const QString html = HelpContents::readPage(docs, file.chopped(5));
        auto it = re.globalMatch(html);
        while (it.hasNext()) {
            const QUrl url(it.next().captured(1));
            const QByteArray what = (file + " -> " + url.toString()).toUtf8();
            if (!url.scheme().isEmpty()) continue;
            if (url.path().isEmpty())
                QVERIFY2(html.contains("name=\"" + url.fragment() + "\""), what);
            else
                QVERIFY2(QFileInfo::exists(docs + "/" + url.path()), what);
        }
    }
}

void TstHelpDocs::searchFindsAndRanks()
{
    QVERIFY(HelpContents::search(docs, "  ").isEmpty());
    QVERIFY(HelpContents::search(docs, "zzqqxx").isEmpty());

    auto names = [this](const QList<HelpContents::Hit> &hits) {
        QStringList s;
        for (const auto &h : hits) s << c.topics.at(h.topic).name;
        return s;
    };
    const auto wb = HelpContents::search(docs, "White Balance");
    QVERIFY(names(wb).contains("developbasichelp"));
    for (const auto &h : wb)
        QCOMPARE(h.match.toLower(), QString("white balance"));

    // pages with the word in the title come before every other
    const auto curves = HelpContents::search(docs, "curves");
    QCOMPARE(names(curves).first(), QString("developcurveshelp"));
    QVERIFY(curves.size() > 1);
    bool others = false;
    for (const auto &h : curves) {
        if (!h.inTitle) others = true;
        QVERIFY(!(others && h.inTitle));
    }

    // typed text is shown as text, never as HTML
    const QString html = HelpContents::resultsHtml(c, "<b>x", {});
    QVERIFY(html.contains("&lt;b&gt;x"));
}

void TstHelpDocs::searchReadsVisibleText()
{
    const QStringList lines = HelpContents::textLines(
        "<html><head><title>no</title></head><body><!-- <p>no</p> -->"
        "<h1>A &amp; B</h1><p>one\ntwo <b>th</b>ree&nbsp;&mdash; &#8722;100 &#x41;</p>"
        "<table><tr><td>x</td><td>y &lt; z</td></tr></table></body></html>");
    const QStringList expected = {"A & B",
        QString("one two three ") + QChar(0x2014) + " " + QChar(0x2212) + "100 A",
        "x", "y < z"};
    QCOMPARE(lines, expected);
}

QTEST_GUILESS_MAIN(TstHelpDocs)
#include "tst_helpdocs.moc"
