#ifndef HELPASSEMBLER_H
#define HELPASSEMBLER_H

#include <QFile>
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

/*
    HelpAssembler -- builds the general help document (Docs/winnowhelp.html) at open
    time, so every help page has exactly one copy of its text. Pure (files and strings,
    no widgets), so it is unit-tested by tst_helpdocs.

    The general page holds a table of contents whose links name other help pages by
    base name: <a href="#developbasichelp">Basic</a>. For each such link, in document
    order, whose page <docsDir>/<name>.html exists, the page's <body> is appended as a
    chapter headed by an "up to Contents" link that also carries <a name="<name>">.
    Any <style> blocks in a page's <head> are carried into the combined <head>. Links
    with no matching file (#overview, #contents) are ordinary in-page anchors and are
    left alone, so a page without such links passes through unchanged.

    Adding a help page = one TOC line in winnowhelp.html; tst_helpdocs fails until it
    is there (or the page is on its exclude list).
*/
namespace HelpAssembler {

// Base names of the pages a document links to as "#name", in order, without repeats.
inline QStringList linkedNames(const QString &html)
{
    // not a raw string: moc misparses R"(...)" holding quotes and loses the namespace
    static const QRegularExpression re("href\\s*=\\s*\"#([A-Za-z0-9_]+)\"");
    QStringList names;
    QSet<QString> seen;
    auto it = re.globalMatch(html);
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        if (!seen.contains(name)) {
            seen.insert(name);
            names.append(name);
        }
    }
    return names;
}

// The HTML between <body ...> and </body>; the whole text when there is no <body>.
inline QString bodyOf(const QString &html)
{
    static const QRegularExpression open("<body[^>]*>",
                                         QRegularExpression::CaseInsensitiveOption);
    const auto m = open.match(html);
    if (!m.hasMatch()) return html;
    const qsizetype start = m.capturedEnd();
    qsizetype end = html.indexOf("</body>", start, Qt::CaseInsensitive);
    if (end < 0) end = html.size();
    return html.mid(start, end - start);
}

// Every <style>...</style> block in a page, concatenated.
inline QString stylesOf(const QString &html)
{
    static const QRegularExpression re("<style[^>]*>.*?</style>",
        QRegularExpression::CaseInsensitiveOption |
        QRegularExpression::DotMatchesEverythingOption);
    QString styles;
    auto it = re.globalMatch(html);
    while (it.hasNext()) styles += it.next().captured(0) + "\n";
    return styles;
}

/* One group of the Contents (an <h3> heading) and its links, in document order. A link
   is the page base name (or in-page anchor, e.g. "overview") and its visible text.
   Help > Topics is built from this (MW::createHelpMenu). */
struct ContentsTopic { QString name; QString label; };
struct ContentsSection { QString title; QList<ContentsTopic> topics; };

// Visible text of HTML: tags dropped, common entities decoded, spaces squeezed.
inline QString plainText(QString s)
{
    static const QRegularExpression tag("<[^>]*>");
    s.remove(tag);
    s.replace("&ldquo;", "\"").replace("&rdquo;", "\"").replace("&rsquo;", "'")
     .replace("&nbsp;", " ").replace("&lt;", "<").replace("&gt;", ">")
     .replace("&amp;", "&");
    return s.simplified();
}

/* The Contents of the general help: every <h3> group and its "#name" links, from the
   Contents heading up to the first chapter link (class="toclink"), so links in the
   Overview text below it are not counted. Links before the first <h3> are ignored. */
inline QList<ContentsSection> contentsSections(const QString &html)
{
    qsizetype start = html.indexOf(">Contents<", 0, Qt::CaseInsensitive);
    if (start < 0) start = 0;
    qsizetype end = html.indexOf("class=\"toclink\"", start);
    if (end < 0) end = html.size();
    const QString toc = html.mid(start, end - start);

    // not a raw string: moc misparses R"(...)" holding quotes and loses the namespace
    static const QRegularExpression re(
        "<h3[^>]*>(.*?)</h3>|<a\\s+href\\s*=\\s*\"#([A-Za-z0-9_]+)\"[^>]*>(.*?)</a>",
        QRegularExpression::CaseInsensitiveOption |
        QRegularExpression::DotMatchesEverythingOption);
    QList<ContentsSection> sections;
    auto it = re.globalMatch(toc);
    while (it.hasNext()) {
        const auto m = it.next();
        if (!m.captured(1).isNull()) {
            sections.append({plainText(m.captured(1)), {}});
        } else if (!sections.isEmpty()) {
            sections.last().topics.append({m.captured(2), plainText(m.captured(3))});
        }
    }
    return sections;
}

inline QString assemble(const QString &tocHtml, const QString &docsDir)
{
    QString chapters;
    QString styles;
    for (const QString &name : linkedNames(tocHtml)) {
        QFile f(docsDir + "/" + name + ".html");
        if (!f.open(QIODevice::ReadOnly)) continue;     // an in-page anchor, not a page
        const QString page = QString::fromUtf8(f.readAll());
        styles += stylesOf(page);
        /* The name rides on the link: an empty <a name></a> between blocks (after a
           </ul>, say) is dropped by Qt's HTML importer, so the jump would go nowhere.
           A faint rule under the link separates the chapter from the one before it
           (help.css hr.chapterrule). */
        chapters += "\n<p class=\"toclink\"><a name=\"" + name + "\" href=\"#contents\">"
                    "&uarr; Contents</a></p>\n<hr class=\"chapterrule\">\n"
                    + bodyOf(page);
    }
    if (chapters.isEmpty()) return tocHtml;

    QString html = tocHtml;
    if (!styles.isEmpty()) {
        const qsizetype head = html.indexOf("</head>", 0, Qt::CaseInsensitive);
        if (head >= 0) html.insert(head, styles);
        else html.prepend(styles);
    }
    const qsizetype body = html.lastIndexOf("</body>", -1, Qt::CaseInsensitive);
    if (body >= 0) html.insert(body, chapters);
    else html += chapters;
    return html;
}

} // namespace HelpAssembler

#endif // HELPASSEMBLER_H
