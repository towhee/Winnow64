#include "htmlwindow.h"
#include "helpassembler.h"
#include "findbar.h"
#include "Main/global.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif

HtmlWindow::HtmlWindow(const QString &title,
                       const QString &htmlPath,
                       const QSize &windowSize,
                       const QRect mwRect,
                       QWidget *parent) : QScrollArea(parent)
{
    // parented so MW (or owning dialog) closing destroys this window too;
    // WA_DeleteOnClose frees memory when the user closes it.
    //
    // Qt::Dialog (not Qt::Window) is deliberate: when opened from a dialog run
    // with exec() (e.g. IngestDlg), macOS runs a native NSApp modal session that
    // blocks every other window at the OS level — Qt's transient-parent exemption
    // does not apply to it. A Qt::Dialog top-level is backed by an NSPanel, whose
    // -worksWhenModal returns YES for a transient child of the modal window, so
    // this help window stays interactive (focus/scroll/close) alongside the
    // still-usable dialog. Qt::Window would create a plain NSWindow that the
    // modal session blocks until the dialog closes. Do not change back to
    // Qt::Window.
    setWindowFlag(Qt::Dialog);
    setAttribute(Qt::WA_DeleteOnClose);

/*
    This opens a modeless window containing the html document. The window will have
    a minimum size of size. The html and any other resources such as images need to
    be in Winnow resources. Example usage:

    HtmlWindow *w = new HtmlWindow("Winnow - Embellish",
                                   ":/Docs/embellishhelp.html",
                                   QSize(980, 760));

    and the associated file embellishhelp.html, which includes:

    <!DOCTYPE html>
    <html>
    <body>
    <img src="qrc:/Docs/images/EmbelCoordSystem.png">
    </body>
    </html>

    Note the path syntax within the html to EmbelCoordSystem.png
*/
    setWindowTitle(title);
    text = new QTextBrowser;
    /* Links are handled here rather than by QTextBrowser: the document is loaded with
       setHtml() (no source URL), so "#name" jumps are scrolled to explicitly (the
       general help's table of contents), and anything else opens externally.
       A relative link to another help page (href="developrawdecodehelp.html") jumps
       to that page's chapter when this window is the assembled general help, and
       otherwise opens the page in a help window of its own. */
    text->setOpenLinks(false);
    connect(text, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        if (url.scheme().isEmpty() && url.path().isEmpty() && url.hasFragment()) {
            text->scrollToAnchor(url.fragment());
            return;
        }
        if (url.scheme().isEmpty() && url.path().endsWith(".html")) {
            const QString name = QFileInfo(url.path()).completeBaseName();
            if (chapters.contains(name)) {
                text->scrollToAnchor(name);
                return;
            }
            const QString path = QFileInfo(this->htmlPath).path() + "/" + url.path();
            if (QFile::exists(path)) {
                new HtmlWindow("Winnow - " + pageTitle(path), path, text->minimumSize(),
                               geometry(), parentWidget());
                return;
            }
        }
        QDesktopServices::openUrl(url);
    });
    text->setMinimumWidth(windowSize.width());
    text->setMinimumHeight(windowSize.height());
    text->setContentsMargins(9,9,9,9);

    /* Find bar above the page (Cmd/Ctrl+F, handled in event()). Every match is
       highlighted; the current one is brighter and scrolled into view. */
    findBar = new FindBar(text);

    this->htmlPath = htmlPath;
    applyStyle();                       // builds the font-scaled style and renders

    QVBoxLayout *vLayout = new QVBoxLayout;
    vLayout->setContentsMargins(0,0,0,0);
    vLayout->setSpacing(0);
    vLayout->addWidget(findBar);
    vLayout->addWidget(text);
    setLayout(vLayout);

    // Enable Cmd+C (Mac) / Ctrl+C (Win) — right-click Copy works without this,
    // but the standard shortcut is otherwise swallowed by the main window.
    QAction *copyAction = new QAction(this);
    copyAction->setShortcut(QKeySequence::Copy);
    addAction(copyAction);
    connect(copyAction, &QAction::triggered, text, &QTextBrowser::copy);

    /* The screen to open on. mwRect can reach off every screen: the Develop panel
       passes its whole widget rect, which with many sections expanded runs far below
       the bottom of the screen, so screenAt(center) is null (crashed on Windows).
       Fall back to the rect's top left, the parent's screen, then the primary. */
    QScreen *scr = QGuiApplication::screenAt(mwRect.center());
    if (!scr) scr = QGuiApplication::screenAt(mwRect.topLeft());
    if (!scr && parent) scr = parent->screen();
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QRect screenRect = scr ? scr->availableGeometry() : mwRect;

    // Center w over the part of mwRect that is on that screen
    QRect over = mwRect.intersected(screenRect);
    if (over.isEmpty()) over = screenRect;
    int x = over.x() + (over.width() - windowSize.width()) / 2;
    int y = over.y() + (over.height() - windowSize.height()) / 2;

    // Adjust if w extends outside the current monitor
    if (x + windowSize.width() > screenRect.right()) {
        x = screenRect.right() - windowSize.width();
    }
    if (x < screenRect.left()) {
        x = screenRect.left();
    }
    if (y + windowSize.height() > screenRect.bottom()) {
        y = screenRect.bottom() - windowSize.height();
    }
    if (y < screenRect.top()) {
        y = screenRect.top();
    }

    move(x, y);

#ifdef Q_OS_WIN
    Win::setTitleBarColor(winId(), G::backgroundColor);
#endif
    show();
    // Bring it in front of the owning dialog and give it focus; show() alone
    // leaves it stacked behind the active (modal) dialog.
    raise();
    activateWindow();

    instances.append(this);
}

QList<HtmlWindow*> HtmlWindow::instances;

// The text of a help page's first <h1>, for the title of the window it opens in.
QString HtmlWindow::pageTitle(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QFileInfo(path).completeBaseName();
    static const QRegularExpression re("<h1[^>]*>(.*?)</h1>",
        QRegularExpression::CaseInsensitiveOption |
        QRegularExpression::DotMatchesEverythingOption);
    const auto m = re.match(QString::fromUtf8(f.readAll()));
    if (!m.hasMatch()) return QFileInfo(path).completeBaseName();
    return m.captured(1).remove(QRegularExpression("<[^>]*>")).simplified();
}

HtmlWindow::~HtmlWindow()
{
    instances.removeAll(this);
}

void HtmlWindow::refreshOpenWindows()
{
    // instances only shrinks via the destructor (WA_DeleteOnClose), not during
    // applyStyle(), so iterating it directly is safe.
    for (HtmlWindow *w : instances) w->applyStyle();
}

void HtmlWindow::applyStyle()
{
    // setHtml() resets the scroll position, so remember it and restore below —
    // a live font change (refreshOpenWindows) shouldn't fling the reader    to the
    // top. The mapping isn't exact across a font resize, but it stays close.
    const int scrollPos = text->verticalScrollBar()->value();

    // Scale help headings with the app font (G::fontSize, in px). help.css's
    // design heading sizes assume the default app font of 12px, so scale them by
    // G::fontSize/12. Body text is set to the app font size (G::strFontSize)
    // directly. Qt's rich-text CSS subset has no %/em font-size, so all sizes are
    // absolute px.
    const qreal scale = (G::fontSize > 0 ? G::fontSize : 12) / 12.0;
    const int bodyPx = (G::strFontSize.toInt() > 0 ? G::strFontSize.toInt() : 12);

    // shared stylesheet for all help pages; per-page <style> blocks override
    QFile cssFile(":/Docs/help.css");
    if (cssFile.open(QIODevice::ReadOnly)) {
        QString css = cssFile.readAll();
        cssFile.close();
        // Render help text in the app (OS system) font and override help.css's
        // fixed sizes/colors with theme-tied ones (later equal-specificity rule
        // wins). Qt's HTML importer styles block text from per-element rules, not
        // the "body" selector (which styles only the unused root frame), so we set
        // the actual text tags (p, li, td, th, div) plus the headings — the same
        // mechanism that scales them. Spans inherit from their block parent;
        // code/pre keep help.css's monospace family. Heading colors come from
        // G::header1/2/3Color and override help.css's static h1/h2/h3 colors.
        // Body text takes G::textColor (the "Application text luminousity"
        // preference): help.css's body color is inherited by every block, so it
        // must be overridden here or the text stays a fixed grey.
        // Keep sizes in sync with help.css.
        const QString family = QApplication::font().family();
        css += QString(
            "\nbody, p, li, td, th, div, h1, h2, h3 { font-family: \"%1\"; }"
            "\nbody, p, li, td, th, div { font-size: %2px; color: %9; }"
            "\nh1 { font-size: %3px; color: %6; }"
            "\nh2 { font-size: %4px; color: %7; }"
            "\nh3 { font-size: %5px; color: %8; }")
            .arg(family)
            .arg(bodyPx)
            .arg(qRound(22 * scale))
            .arg(qRound(18 * scale))
            .arg(qRound(15 * scale))
            .arg(G::header1Color.name())
            .arg(G::header2Color.name())
            .arg(G::header3Color.name())
            .arg(G::textColor.name());
        text->document()->setDefaultStyleSheet(css);
    }
    // base URL lets <img src="images/foo.png"> resolve relative to the html file
    text->document()->setBaseUrl(QUrl("qrc" + QFileInfo(htmlPath).path() + "/"));
    QFile f(htmlPath);
    if (f.open(QIODevice::ReadOnly)) {
        // a page whose links name other help pages (winnowhelp.html) gets them appended
        const QString html = QString::fromUtf8(f.readAll());
        f.close();
        const QString docsDir = QFileInfo(htmlPath).path();
        chapters.clear();
        for (const QString &name : HelpAssembler::linkedNames(html))
            if (QFile::exists(docsDir + "/" + name + ".html")) chapters.insert(name);
        text->setHtml(HelpAssembler::assemble(html, docsDir));
    }
    // Keep text off the window frame: a margin of about one character, set here (after
    // setHtml) so it tracks a live font change. Qt's default is only 4px.
    text->document()->setDocumentMargin(bodyPx);
    // G::css's `QWidget { font-size }` sets the browser's default font; match it
    // to the scaled help size so any text not in a sized block element (above)
    // scales too. The per-element rules in the document stylesheet do the rest.
    text->setStyleSheet(G::css + QString("\nQTextBrowser { font-size: %1px; }").arg(bodyPx));

    text->verticalScrollBar()->setValue(scrollPos);

    // setHtml() dropped the highlights: search the new document again
    findBar->setStyleSheet(G::css);
    findBar->refresh();
}

bool HtmlWindow::event(QEvent *e)
{
    // Accept ShortcutOverride so Cmd+C / Ctrl+C is delivered as a key press here
    // instead of being routed to MW's global shortcuts. The find keys act here, as
    // the override swallows any QAction shortcut this window could carry.
    if (e->type() == QEvent::ShortcutOverride) {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (ke->matches(QKeySequence::Find)) findBar->focusFind();
        else if (ke->matches(QKeySequence::FindNext)) findBar->step(+1);
        else if (ke->matches(QKeySequence::FindPrevious)) findBar->step(-1);
        e->accept();
        return true;
    }
    return QScrollArea::event(e);
}
