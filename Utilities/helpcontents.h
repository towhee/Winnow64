#ifndef HELPCONTENTS_H
#define HELPCONTENTS_H

#include <QFile>
#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

/*
    HelpContents -- the structure of the help, read from the Contents of
    Docs/winnowhelp.html, and what is built from it. Pure (files and strings, no
    widgets), so it is unit-tested by tst_helpdocs.

    The Contents is the ONLY place the order and the parent / child relationships of the
    help pages are written down. A group is an <h3>; a topic is a link to its page,
    <a href="developbasichelp.html">Basic</a>; a <ul> nested in a topic's <li> holds
    its children. From it come:

      decorate      the path at the top of every page and the links at the bottom
                    (topics in this section, Next, Previous, Up, Contents)
      search        All help, over every page in the Contents
      parse         Help > Topics (MW::createHelpMenu)

    Adding a help page = one line in the Contents; tst_helpdocs fails until it is there
    (or the page is on its exclude list). Nothing is typed into the pages themselves.
*/
namespace HelpContents {

// Base name of the page that holds the Contents.
inline const QString kContentsPage = "winnowhelp";

struct Topic {
    QString name;               // base name of the page in Docs/
    QString labelHtml;          // its text in the Contents, as written
    QString label;              // the same as plain text
    int group = -1;             // index into Contents::groups
    int parent = -1;            // index into Contents::topics, -1 = directly in a group
    QList<int> children;
};

struct Contents {
    QStringList groups;         // <h3> headings, as written (HTML)
    QList<Topic> topics;        // reading order: a parent, then its children

    int indexOf(const QString &name) const
    {
        for (int i = 0; i < topics.size(); ++i)
            if (topics.at(i).name == name) return i;
        return -1;
    }
};

// Character entities to text: the named ones the pages use, and all numeric ones.
inline QString decodeEntities(QString s)
{
    static const QRegularExpression numeric("&#(x?)([0-9A-Fa-f]+);");
    qsizetype from = 0;
    while (true) {
        const auto m = numeric.match(s, from);
        if (!m.hasMatch()) break;
        bool ok = false;
        const char32_t code = m.captured(2).toUInt(&ok, m.captured(1).isEmpty() ? 10 : 16);
        const QString ch = ok ? QString::fromUcs4(&code, 1) : QString();
        s.replace(m.capturedStart(), m.capturedLength(), ch);
        from = m.capturedStart() + ch.size();
    }
    static const QList<QPair<QString, QString>> named = {
        {"&ldquo;", QString(QChar(0x201C))}, {"&rdquo;", QString(QChar(0x201D))},
        {"&lsquo;", QString(QChar(0x2018))}, {"&rsquo;", QString(QChar(0x2019))},
        {"&mdash;", QString(QChar(0x2014))}, {"&ndash;", QString(QChar(0x2013))},
        {"&minus;", QString(QChar(0x2212))}, {"&times;", QString(QChar(0x00D7))},
        {"&deg;",   QString(QChar(0x00B0))}, {"&hellip;", QString(QChar(0x2026))},
        {"&uarr;",  QString(QChar(0x2191))}, {"&darr;", QString(QChar(0x2193))},
        {"&larr;",  QString(QChar(0x2190))}, {"&rarr;", QString(QChar(0x2192))},
        {"&nbsp;",  " "}, {"&quot;", "\""}, {"&lt;", "<"}, {"&gt;", ">"},
        {"&amp;",   "&"}        // last, so "&amp;lt;" stays "&lt;"
    };
    for (const auto &e : named) s.replace(e.first, e.second);
    return s;
}

// Visible text of a piece of HTML on one line: tags dropped, entities decoded.
inline QString plainText(QString s)
{
    static const QRegularExpression tag("<[^>]*>");
    s.remove(tag);
    return decodeEntities(s).simplified();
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

/* The visible text of a page, one line per block (paragraph, list item, table cell),
   so a search phrase cannot match across two blocks, as Find on the page cannot. */
inline QStringList textLines(const QString &html)
{
    static const QRegularExpression comment("<!--.*?-->",
        QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression block(
        "</?(p|h[1-6]|ul|ol|li|table|tr|th|td|div|pre|br|hr)\\b[^>]*>",
        QRegularExpression::CaseInsensitiveOption);
    QString s = bodyOf(html);
    s.remove(comment);
    s.replace('\n', ' ');
    s.replace(block, "\n");
    QStringList lines;
    for (const QString &line : s.split('\n')) {
        const QString t = plainText(line);
        if (!t.isEmpty()) lines << t;
    }
    return lines;
}

// Everything after the Contents heading, where the groups and topics are.
inline qsizetype contentsStart(const QString &html)
{
    return qMax<qsizetype>(0, html.indexOf(">Contents<", 0, Qt::CaseInsensitive));
}

inline Contents parse(const QString &html)
{
    // not a raw string: moc misparses R"(...)" holding quotes and loses the namespace
    static const QRegularExpression re(
        "<h3[^>]*>(.*?)</h3>|(<ul\\b)|(</ul>)"
        "|<a\\s+href\\s*=\\s*\"([A-Za-z0-9_]+)\\.html\"[^>]*>(.*?)</a>",
        QRegularExpression::CaseInsensitiveOption |
        QRegularExpression::DotMatchesEverythingOption);
    Contents c;
    QList<int> open;            // the latest topic at each depth of open <ul>
    auto it = re.globalMatch(html, contentsStart(html));
    while (it.hasNext()) {
        const auto m = it.next();
        if (!m.captured(1).isEmpty()) {
            c.groups << m.captured(1).simplified();
            open.clear();
        }
        else if (!m.captured(2).isEmpty()) {
            open << -1;
        }
        else if (!m.captured(3).isEmpty()) {
            if (!open.isEmpty()) open.removeLast();
        }
        else if (!m.captured(4).isEmpty() && !c.groups.isEmpty() && !open.isEmpty()) {
            Topic t;
            t.name = m.captured(4);
            t.labelHtml = m.captured(5).simplified();
            t.label = plainText(t.labelHtml);
            t.group = int(c.groups.size()) - 1;
            t.parent = open.size() > 1 ? open.at(open.size() - 2) : -1;
            const int index = int(c.topics.size());
            if (t.parent >= 0) c.topics[t.parent].children << index;
            open.last() = index;
            c.topics << t;
        }
    }
    return c;
}

inline QString readPage(const QString &docsDir, const QString &name)
{
    QFile f(docsDir + "/" + name + ".html");
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

/* The Contents of docsDir, read once: the pages are resources, so they cannot change
   while Winnow runs. GUI thread only, like the cache in search(). */
inline const Contents &contentsOf(const QString &docsDir)
{
    static QHash<QString, Contents> cache;
    auto it = cache.find(docsDir);
    if (it == cache.end())
        it = cache.insert(docsDir, parse(readPage(docsDir, kContentsPage)));
    return it.value();
}

// Name of the anchor on a group's heading in the Contents.
inline QString groupAnchor(const QString &groupHtml)
{
    static const QRegularExpression other("[^a-z0-9]");
    return "group_" + plainText(groupHtml).toLower().remove(other);
}

inline QString link(const QString &href, const QString &labelHtml)
{
    return "<a href=\"" + href + "\">" + labelHtml + "</a>";
}

inline QString topicLink(const Topic &t)
{
    return link(t.name + ".html", t.labelHtml);
}

inline QString groupLink(const Contents &c, int group)
{
    const QString title = c.groups.at(group);
    return link(kContentsPage + ".html#" + groupAnchor(title), title);
}

// "Winnow Help > Develop > Develop Module > Basic", every part but the last a link.
inline QString pathHtml(const Contents &c, int index)
{
    QStringList parts;
    parts << c.topics.at(index).labelHtml;
    for (int i = c.topics.at(index).parent; i >= 0; i = c.topics.at(i).parent)
        parts.prepend(topicLink(c.topics.at(i)));
    parts.prepend(groupLink(c, c.topics.at(index).group));
    parts.prepend(link(kContentsPage + ".html", "Winnow Help"));
    return "\n<p class=\"helppath\">" + parts.join(" &gt; ") + "</p>\n";
}

inline QString navRow(const QString &title, const QString &linkHtml)
{
    return "<p class=\"helpnav\"><b>" + title + ":</b> " + linkHtml + "</p>\n";
}

/* The links at the foot of a page. index = the topic, or -1 for a page that is not in
   the Contents, which gets only the way back to it. */
inline QString footerHtml(const Contents &c, int index)
{
    QString s = "\n<hr class=\"chapterrule\">\n";
    if (index < 0)
        return s + navRow("Contents", link(kContentsPage + ".html", "Winnow Help"));

    const Topic &t = c.topics.at(index);
    if (!t.children.isEmpty()) {
        s += "<p class=\"helpnav\"><b>Topics in this section:</b></p>\n<ul>\n";
        for (int child : t.children)
            s += "<li>" + topicLink(c.topics.at(child)) + "</li>\n";
        s += "</ul>\n";
    }
    if (index + 1 < c.topics.size())
        s += navRow("Next", topicLink(c.topics.at(index + 1)));
    if (index > 0)
        s += navRow("Previous", topicLink(c.topics.at(index - 1)));
    s += navRow("Up", t.parent >= 0 ? topicLink(c.topics.at(t.parent))
                                    : groupLink(c, t.group));
    s += navRow("Contents", link(kContentsPage + ".html#" + t.name,
                                 "show this topic in Winnow Help"));
    return s;
}

/* The Contents page with an anchor on every group and topic, and the one named by here
   (a topic's page name or a groupAnchor) highlighted. Every anchor is inside a heading
   or a link: Qt's HTML importer drops an empty <a name></a> between blocks. */
inline QString contentsHtml(QString html, const Contents &c, const QString &here)
{
    const qsizetype start = contentsStart(html);
    const QString intro = html.left(start);
    html = html.mid(start);
    auto mark = [&here](const QString &name, const QString &s) {
        return name == here ? "<span class=\"here\">" + s + "</span>" : s;
    };
    for (const QString &g : c.groups) {
        const QString a = groupAnchor(g);
        // beside the text, not round it, or the heading takes the color of a link
        html.replace("<h3>" + g + "</h3>",
                     "<h3><a name=\"" + a + "\"></a>" + mark(a, g) + "</h3>");
    }
    for (const Topic &t : c.topics) {
        const QString open = "<a href=\"" + t.name + ".html\">";
        const qsizetype at = html.indexOf(open);
        if (at < 0) continue;
        const qsizetype text = at + open.size();
        const qsizetype end = html.indexOf("</a>", text);
        if (end < 0) continue;
        html.replace(at, end - at, "<a name=\"" + t.name + "\" href=\"" + t.name
                     + ".html\">" + mark(t.name, html.mid(text, end - text)));
    }
    return intro + html;
}

/* A page as the reader sees it: the path above it and the links below. here applies to
   the Contents page only (contentsHtml). */
inline QString decorate(QString html, const QString &name, const Contents &c,
                        const QString &here = QString())
{
    QString top, foot;
    if (name == kContentsPage) {
        html = contentsHtml(html, c, here);
        if (!c.topics.isEmpty())
            foot = "\n<hr class=\"chapterrule\">\n"
                   + navRow("Next", topicLink(c.topics.first()));
    }
    else {
        const int index = c.indexOf(name);
        if (index >= 0) top = pathHtml(c, index);
        foot = footerHtml(c, index);
    }
    const qsizetype end = html.lastIndexOf("</body>", -1, Qt::CaseInsensitive);
    if (end >= 0) html.insert(end, foot);
    else html += foot;
    static const QRegularExpression body("<body[^>]*>",
                                         QRegularExpression::CaseInsensitiveOption);
    const auto m = body.match(html);
    html.insert(m.hasMatch() ? m.capturedEnd() : 0, top);
    return html;
}

struct Hit {
    int topic = -1;             // index into Contents::topics
    int count = 0;              // matches in the page's text
    bool inTitle = false;       // the topic's Contents text matches
    QString before, match, after;   // the first match with the text round it
};

/* Every page in the Contents that contains text (any case), pages whose title matches
   first, otherwise in Contents order. */
inline QList<Hit> search(const QString &docsDir, const QString &text)
{
    const QString what = text.simplified();
    if (what.isEmpty()) return {};

    static QHash<QString, QList<QStringList>> cache;    // the lines of each topic's page
    const Contents &c = contentsOf(docsDir);
    auto it = cache.find(docsDir);
    if (it == cache.end()) {
        QList<QStringList> pages;
        for (const Topic &t : c.topics) pages << textLines(readPage(docsDir, t.name));
        it = cache.insert(docsDir, pages);
    }

    const int around = 70;      // characters of context on each side
    QList<Hit> titles, others;
    for (int i = 0; i < c.topics.size(); ++i) {
        Hit h;
        h.topic = i;
        h.inTitle = c.topics.at(i).label.contains(what, Qt::CaseInsensitive);
        for (const QString &line : it.value().at(i)) {
            const int n = int(line.count(what, Qt::CaseInsensitive));
            if (n && !h.count) {
                const qsizetype at = line.indexOf(what, 0, Qt::CaseInsensitive);
                qsizetype from = qMax<qsizetype>(0, at - around);
                qsizetype to = qMin(line.size(), at + what.size() + around);
                // whole words at both ends
                if (from > 0) {
                    const qsizetype sp = line.indexOf(' ', from);
                    if (sp >= 0 && sp < at) from = sp + 1;
                }
                if (to < line.size()) {
                    const qsizetype sp = line.lastIndexOf(' ', to);
                    if (sp >= at + what.size()) to = sp;
                }
                const QString dots(QChar(0x2026));
                h.before = (from > 0 ? dots : QString()) + line.mid(from, at - from);
                h.match = line.mid(at, what.size());
                h.after = line.mid(at + what.size(), to - at - what.size())
                          + (to < line.size() ? dots : QString());
            }
            h.count += n;
        }
        if (h.inTitle) titles << h;
        else if (h.count) others << h;
    }
    return titles + others;
}

// The page All help shows: each topic found, where it belongs, and a line of its text.
inline QString resultsHtml(const Contents &c, const QString &text, const QList<Hit> &hits)
{
    const QString what = text.simplified().toHtmlEscaped();
    QString s = "<html><body>\n<p class=\"helppath\">"
                + link(kContentsPage + ".html", "Winnow Help") + " &gt; Search</p>\n"
                "<h1>Search all help</h1>\n";
    if (what.isEmpty())
        return s + "<p>Type what you are looking for in the <b>Find</b> field above.</p>"
                   "\n</body></html>";
    if (hits.isEmpty())
        return s + "<p>No topic contains <b>" + what + "</b>. Try a shorter or a "
                   "different word.</p>\n</body></html>";
    s += "<p>" + QString(hits.size() == 1 ? "1 topic contains" : "%1 topics contain")
                     .replace("%1", QString::number(hits.size()))
         + " <b>" + what + "</b>:</p>\n";
    for (const Hit &h : hits) {
        const Topic &t = c.topics.at(h.topic);
        s += "<h3>" + topicLink(t) + "</h3>\n<p>";
        if (h.count)
            s += h.before.toHtmlEscaped() + "<span class=\"here\">"
                 + h.match.toHtmlEscaped() + "</span>" + h.after.toHtmlEscaped()
                 + "<br>";
        s += "<span class=\"faint\">" + c.groups.at(t.group);
        if (h.count > 1) s += ", found " + QString::number(h.count) + " times";
        s += "</span></p>\n";
    }
    return s + "</body></html>";
}

} // namespace HelpContents

#endif // HELPCONTENTS_H
