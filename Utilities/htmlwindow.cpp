#include "htmlwindow.h"
#include "helpcontents.h"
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
       setHtml() (no source URL). Queued, because following one replaces the document
       the browser is still handling the click in. */
    text->setOpenLinks(false);
    connect(text, &QTextBrowser::anchorClicked, this, &HtmlWindow::linkClicked,
            Qt::QueuedConnection);
    text->setMinimumWidth(windowSize.width());
    text->setMinimumHeight(windowSize.height());
    text->setContentsMargins(9,9,9,9);

    /* Find bar above the page (Cmd/Ctrl+F, handled in event()). Every match is
       highlighted; the current one is brighter and scrolled into view. */
    findBar = new FindBar(text);
    findBar->addAllHelpButton();
    connect(findBar, &FindBar::findChanged, this, &HtmlWindow::findChanged);
    connect(findBar, &FindBar::allHelpChanged, this, &HtmlWindow::allHelpChanged);

    topRow = new QWidget;
    auto arrowButton = [this](Qt::ArrowType arrow) {
        QToolButton *btn = new QToolButton(topRow);
        btn->setArrowType(arrow);
        btn->setFocusPolicy(Qt::NoFocus);
        return btn;
    };
    backBtn = arrowButton(Qt::LeftArrow);
    forwardBtn = arrowButton(Qt::RightArrow);
    connect(backBtn, &QToolButton::clicked, this, &HtmlWindow::goBack);
    connect(forwardBtn, &QToolButton::clicked, this, &HtmlWindow::goForward);
    QHBoxLayout *topLayout = new QHBoxLayout(topRow);
    topLayout->setContentsMargins(9,0,0,0);
    topLayout->addWidget(backBtn);
    topLayout->addWidget(forwardBtn);
    topLayout->addWidget(findBar, 1);

    const QString file = htmlPath.section('#', 0, 0);
    docsDir = QFileInfo(file).path();
    here.page = QFileInfo(file).completeBaseName();
    here.anchor = htmlPath.section('#', 1);
    applyStyle();                       // builds the font-scaled style and renders
    updateButtons();

    QVBoxLayout *vLayout = new QVBoxLayout;
    vLayout->setContentsMargins(0,0,0,0);
    vLayout->setSpacing(0);
    vLayout->addWidget(topRow);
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

    /* To the heading once the page has been laid out at the size the window got. */
    if (!here.anchor.isEmpty())
        QTimer::singleShot(0, this, [this] { text->scrollToAnchor(here.anchor); });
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
    text->document()->setBaseUrl(QUrl("qrc" + docsDir + "/"));
    text->setHtml(placeHtml());
    // Keep text off the window frame: a margin of about one character, set here (after
    // setHtml) so it tracks a live font change. Qt's default is only 4px.
    text->document()->setDocumentMargin(bodyPx);
    // G::css's `QWidget { font-size }` sets the browser's default font; match it
    // to the scaled help size so any text not in a sized block element (above)
    // scales too. The per-element rules in the document stylesheet do the rest.
    text->setStyleSheet(G::css + QString("\nQTextBrowser { font-size: %1px; }").arg(bodyPx));

    // setHtml() dropped the highlights: search the new document again
    topRow->setStyleSheet(G::css);
    findBar->refresh();
    if (here.isResults()) setResultsStatus();

    // last: searching scrolls to a match, and this must leave the reader where they were
    scrollTo(scrollPos);
}

void HtmlWindow::scrollTo(int y)
{
/*
    For a page that has only just been set: the browser brings the scroll bar's range up
    to date later, in the event loop, so near the bottom of a page setValue alone would
    stop short.
*/
    QScrollBar *vbar = text->verticalScrollBar();
    const int bottom = qCeil(text->document()->size().height())
                       - text->viewport()->height();
    if (y > vbar->maximum() && bottom > vbar->maximum()) vbar->setMaximum(bottom);
    vbar->setValue(y);
}

QString HtmlWindow::placeHtml() const
{
/*
    The page as the reader sees it: its own text with the path and links that
    HelpContents makes from the Contents, or the list of topics All help found.
*/
    const HelpContents::Contents &contents = HelpContents::contentsOf(docsDir);
    if (here.isResults()) {
        return HelpContents::resultsHtml(contents, here.find,
                                         HelpContents::search(docsDir, here.find));
    }
    return HelpContents::decorate(HelpContents::readPage(docsDir, here.page), here.page,
                                  contents, here.anchor);
}

void HtmlWindow::linkClicked(const QUrl &url)
{
/*
    "#name" scrolls to a heading on this page, another help page opens in this window,
    and anything else (a web page) opens outside Winnow. From the All help results the
    Find text goes along, so the page opens at the first place it appears.
*/
    if (url.scheme().isEmpty() && url.path().isEmpty() && url.hasFragment()) {
        here.scroll = text->verticalScrollBar()->value();
        here.find = findBar->text();
        backPlaces << here;
        forwardPlaces.clear();
        text->scrollToAnchor(url.fragment());
        updateButtons();
        return;
    }
    if (url.scheme().isEmpty() && url.path().endsWith(".html")
        && QFile::exists(docsDir + "/" + url.path())) {
        Place place;
        place.page = QFileInfo(url.path()).completeBaseName();
        place.anchor = url.fragment();
        if (here.isResults()) place.find = findBar->text();
        visit(place);
        return;
    }
    QDesktopServices::openUrl(url);
}

void HtmlWindow::visit(const Place &place)
{
    here.scroll = text->verticalScrollBar()->value();
    here.find = findBar->text();
    backPlaces << here;
    forwardPlaces.clear();
    showPlace(place, false);
}

void HtmlWindow::goBack()
{
    if (backPlaces.isEmpty()) return;
    here.scroll = text->verticalScrollBar()->value();
    here.find = findBar->text();
    forwardPlaces << here;
    showPlace(backPlaces.takeLast(), true);
}

void HtmlWindow::goForward()
{
    if (forwardPlaces.isEmpty()) return;
    here.scroll = text->verticalScrollBar()->value();
    here.find = findBar->text();
    backPlaces << here;
    showPlace(forwardPlaces.takeLast(), true);
}

void HtmlWindow::showPlace(const Place &place, bool returning)
{
/*
    Shows place. returning (Back, Forward) puts the reader where they were on it;
    otherwise it opens at its anchor, at the first match of the Find text it was given,
    or at the top.
*/
    here = place;
    findBar->setState(here.find, here.isResults());
    applyStyle();
    updateButtons();

    if (here.isResults()) setWindowTitle("Winnow - Search all help");
    else if (here.page == HelpContents::kContentsPage) setWindowTitle("Winnow - Help");
    else {
        const HelpContents::Contents &contents = HelpContents::contentsOf(docsDir);
        const int i = contents.indexOf(here.page);
        setWindowTitle("Winnow - " + (i >= 0 ? contents.topics.at(i).label
                                      : pageTitle(docsDir + "/" + here.page + ".html")));
    }
    widenToPage();

    QScrollBar *vbar = text->verticalScrollBar();
    if (returning) {
        scrollTo(here.scroll);
        return;
    }
    vbar->setValue(0);
    if (!here.anchor.isEmpty()) {
        text->scrollToAnchor(here.anchor);
        // in the Contents, show the lines above it too: they say what it belongs to
        if (here.page == HelpContents::kContentsPage)
            vbar->setValue(vbar->value() - text->viewport()->height() / 3);
    }
    else if (!here.isResults()) findBar->refresh();     // scrolls to the first match
}

void HtmlWindow::findChanged(const QString &findText)
{
    if (!here.isResults()) return;                      // the bar searches the page
    here.find = findText;
    applyStyle();
    text->verticalScrollBar()->setValue(0);
}

void HtmlWindow::allHelpChanged(bool on)
{
/*
    On: the results take the page's place, and Back returns to it. Off: back to that
    page, keeping what was typed, now searched for on the page.
*/
    const QString findText = findBar->text();
    if (on) {
        findBar->setState(findText, false);     // the page is left with its own search
        Place results;
        results.find = findText;
        visit(results);
        findBar->focusFind();
        return;
    }
    if (!here.isResults()) return;
    Place place;
    place.page = HelpContents::kContentsPage;
    if (!backPlaces.isEmpty()) place = backPlaces.takeLast();
    here.scroll = text->verticalScrollBar()->value();
    here.find = findText;
    forwardPlaces << here;
    place.find = findText;
    showPlace(place, true);
    findBar->refresh();
}

void HtmlWindow::setResultsStatus()
{
    if (here.find.simplified().isEmpty()) {
        findBar->setStatus(QString());
        return;
    }
    const int n = int(HelpContents::search(docsDir, here.find).size());
    findBar->setStatus(n == 0 ? QString("No matches in help")
                              : QString::number(n) + (n == 1 ? " topic" : " topics"));
}

void HtmlWindow::updateButtons()
{
    auto keys = [](QKeySequence::StandardKey key) {
        const QString s = QKeySequence(key).toString(QKeySequence::NativeText);
        return s.isEmpty() ? QString() : " (" + s + ")";
    };
    backBtn->setEnabled(!backPlaces.isEmpty());
    backBtn->setToolTip(backPlaces.isEmpty()
        ? "Back: this is the first topic you opened in this window"
        : "Back to the topic you were reading before" + keys(QKeySequence::Back));
    forwardBtn->setEnabled(!forwardPlaces.isEmpty());
    forwardBtn->setToolTip(forwardPlaces.isEmpty()
        ? "Forward: available after you have gone back"
        : "Forward to the topic you came back from" + keys(QKeySequence::Forward));
}

void HtmlWindow::widenToPage()
{
/*
    A page with a picture wider than the window (Thumbnail Anatomy) widens it, as far as
    the screen allows, so the picture is not cut off.
*/
    const int missing = text->horizontalScrollBar()->maximum();
    if (missing <= 0 || isMaximized() || isFullScreen() || !screen()) return;
    const QRect available = screen()->availableGeometry();
    const int w = qMin(width() + missing, available.width());
    if (w <= width()) return;
    const int left = qMax(available.left(), qMin(x(), available.right() + 1 - w));
    resize(w, height());
    move(left, y());
}

bool HtmlWindow::event(QEvent *e)
{
    // Accept ShortcutOverride so Cmd+C / Ctrl+C is delivered as a key press here
    // instead of being routed to MW's global shortcuts. The find keys act here, as
    // the override swallows any QAction shortcut this window could carry.
    if (e->type() == QEvent::ShortcutOverride) {
        auto *ke = static_cast<QKeyEvent *>(e);
        const auto mods = ke->modifiers() & ~Qt::KeypadModifier;
        if (ke->key() == Qt::Key_F && mods == (Qt::ControlModifier | Qt::ShiftModifier))
            findBar->toggleAllHelp();
        else if (ke->matches(QKeySequence::Back)) goBack();
        else if (ke->matches(QKeySequence::Forward)) goForward();
        else if (ke->matches(QKeySequence::Find)) findBar->focusFind();
        else if (ke->matches(QKeySequence::FindNext)) findBar->step(+1);
        else if (ke->matches(QKeySequence::FindPrevious)) findBar->step(-1);
        e->accept();
        return true;
    }
    return QScrollArea::event(e);
}
