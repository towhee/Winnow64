#include "Views/keywordspanelmenu.h"

#include "Main/global.h"
#include "Utilities/gradientheader.h"
#include "Utilities/htmlwindow.h"
#include "Utilities/resizegrip.h"

#include <QMenu>
#include <QPointer>
#include <QTimer>

#include <algorithm>

/*  See the header. */

namespace KeywordsPanelMenu {

const char *kBodyName = "KeywordsDockBody";

namespace {

QWidget *bodyOf(QWidget *from)
{
    for (QWidget *w = from; w; w = w->parentWidget())
        if (w->objectName() == kBodyName) return w;
    return nullptr;
}

// dynamic_cast: neither class has _Q_OBJECT, so findChildren<T *> cannot type them
QList<GradientHeader *> bandsOf(QWidget *body)
{
    QList<GradientHeader *> out;
    for (QWidget *w : body->findChildren<QWidget *>())
        if (auto *h = dynamic_cast<GradientHeader *>(w); h && h->isCollapsible()) out << h;
    return out;
}

void fitAll(QWidget *body)
{
    for (QWidget *w : body->findChildren<QWidget *>())
        if (auto *g = dynamic_cast<ResizeGrip *>(w); g && g->CanFit()) g->FitToContent();
}

}   // namespace

void AddPanelItems(QMenu *menu, QWidget *from)
{
    QWidget *body = bodyOf(from);
    if (!menu || !body) return;
    const QList<GradientHeader *> bands = bandsOf(body);
    const bool anyFolded = std::any_of(bands.cbegin(), bands.cend(),
        [](GradientHeader *h) { return !h->isExpanded(); });
    const bool anyOpen = std::any_of(bands.cbegin(), bands.cend(),
        [](GradientHeader *h) { return h->isExpanded(); });

    menu->setToolTipsVisible(true);
    if (!menu->isEmpty()) menu->addSeparator();
    QPointer<QWidget> guard(body);

    QAction *expand = menu->addAction(QObject::tr("Expand all panels"));
    expand->setEnabled(anyFolded);
    expand->setToolTip(anyFolded ? QObject::tr("Open every section of the Keywords panel.")
                                 : QObject::tr("Every section is already open."));
    QObject::connect(expand, &QAction::triggered, body, [guard] {
        if (guard) for (GradientHeader *h : bandsOf(guard)) h->setExpanded(true);
    });

    QAction *collapse = menu->addAction(QObject::tr("Collapse all panels"));
    collapse->setEnabled(anyOpen);
    collapse->setToolTip(anyOpen ? QObject::tr("Fold every section to its band.")
                                 : QObject::tr("Every section is already folded."));
    QObject::connect(collapse, &QAction::triggered, body, [guard] {
        if (guard) for (GradientHeader *h : bandsOf(guard)) h->setExpanded(false);
    });

    QAction *fit = menu->addAction(QObject::tr("Fit all"));
    fit->setToolTip(QObject::tr("Size the tags, Shelf and Suggested to show all their "
                                "keywords, and give the rest of the panel to the Keyword "
                                "list."));
    /*  Twice: the first fit can drop a scroll bar, which widens a section and can
        re-wrap it shorter. */
    QObject::connect(fit, &QAction::triggered, body, [guard] {
        if (!guard) return;
        fitAll(guard);
        QTimer::singleShot(0, guard, [guard] { if (guard) fitAll(guard); });
    });
}

void Show(QWidget *from, const QPoint &globalPos)
{
    QMenu menu(from);
    AddPanelItems(&menu, from);
    menu.addSeparator();
    QAction *help = menu.addAction(QObject::tr("Keywords help"));
    QPointer<QWidget> owner(from);
    QObject::connect(help, &QAction::triggered, from, [owner] {
        if (owner) ShowHelp(owner);
    });
    menu.exec(globalPos);
}

void ShowHelp(QWidget *from)
{
    if (!from) return;
    QWidget *w = from->window();
    new HtmlWindow("Winnow - Keywords", ":/Docs/keywordshelp.html", QSize(720, 640),
                   QRect(w->mapToGlobal(QPoint(0, 0)), w->size()), w);
}

}   // namespace KeywordsPanelMenu
