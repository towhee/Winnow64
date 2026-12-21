#include "Views/keywordshelf.h"

#include "Datamodel/keywordvocab.h"
#include "Main/global.h"
#include "Metadata/keywordpaths.h"
#include "Utilities/gradientheader.h"
#include "Utilities/popup.h"
#include "Utilities/resizegrip.h"

#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QListWidget>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

/*
    See keywordshelf.h. kVocabNodeMime is the Keyword list's drag (Views/keywordtags.cpp
    defines it); the shelf takes it in, and sends out its own.
*/
extern const char *kVocabNodeMime;
const char *KeywordShelf::mimeType = "application/x-winnow-keyword-shelf";

namespace {

const char *kShelfKey = "KeywordShelf";
const char *kShelfHeightKey = "KeywordShelfHeight";
const int kDefaultHeight = 78;
const int kMinHeight = 34;
const int kMaxHeight = 800;

/*  The shelf's list: extended selection, drags out with its own mime type, takes in
    keywords dragged from the Keyword list, and says what it is for while empty. */
class ShelfList : public QListWidget
{
public:
    explicit ShelfList(QWidget *parent) : QListWidget(parent)
    {
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setDragEnabled(true);
        setAcceptDrops(true);
        setDropIndicatorShown(false);
        setDragDropMode(QAbstractItemView::DragDrop);
        setFocusPolicy(Qt::ClickFocus);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setTextElideMode(Qt::ElideMiddle);
    }

    /*  Keywords dropped on the shelf from the Keyword list. */
    std::function<void(const QStringList &)> onAdd;
    /*  A shelf drag that landed nowhere that took it: off the shelf. */
    std::function<void(const QStringList &)> onDraggedAway;

protected:
    void startDrag(Qt::DropActions) override
    {
        QStringList paths;
        for (QListWidgetItem *it : selectedItems())
            paths << it->data(Qt::UserRole).toString();
        if (paths.isEmpty()) return;

        /*  No plain text: a text field would take it, and a drop that something accepts
            is a drop that keeps the keywords on the shelf. */
        QMimeData *mime = new QMimeData;
        mime->setData(KeywordShelf::mimeType, paths.join('\n').toUtf8());
        QDrag *drag = new QDrag(this);
        drag->setMimeData(mime);
        /*  ACCEPTED = USED (the tag zone) or put back (the shelf itself); IGNORED =
            dropped anywhere else, which is how a keyword is taken off the shelf. */
        if (drag->exec(Qt::CopyAction) == Qt::IgnoreAction && onDraggedAway)
            onDraggedAway(paths);
    }

    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (accepts(event->mimeData())) event->acceptProposedAction();
        else event->ignore();
    }

    void dragMoveEvent(QDragMoveEvent *event) override
    {
        if (accepts(event->mimeData())) event->acceptProposedAction();
        else event->ignore();
    }

    void dropEvent(QDropEvent *event) override
    {
        const QMimeData *mime = event->mimeData();
        if (!accepts(mime)) { event->ignore(); return; }
        /*  A list keyword: shelve it. The shelf's own drag: put back, nothing to do --
            but ACCEPTED, so the drag does not read it as "dropped elsewhere". */
        if (mime->hasFormat(kVocabNodeMime) && onAdd) {
            QStringList paths;
            for (const QByteArray &p : mime->data(kVocabNodeMime).split('\n'))
                if (!p.isEmpty()) paths << QString::fromUtf8(p);
            onAdd(paths);
        }
        event->acceptProposedAction();
    }

    void paintEvent(QPaintEvent *event) override
    {
        QListWidget::paintEvent(event);
        if (count() > 0) return;
        QPainter p(viewport());
        p.setPen(G::disabledColor);
        p.drawText(viewport()->rect().adjusted(6, 4, -6, -4),
                   Qt::AlignCenter | Qt::TextWordWrap,
                   tr("Drag keywords here from the Keyword list"));
    }

private:
    static bool accepts(const QMimeData *mime)
    {
        return mime->hasFormat(kVocabNodeMime) || mime->hasFormat(KeywordShelf::mimeType);
    }
};

}   // namespace

KeywordShelf::KeywordShelf(KeywordVocab *vocab, QWidget *parent)
    : QWidget(parent), vocab(vocab)
{
    QVBoxLayout *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(3);

    GradientHeader *header = new GradientHeader(tr("Shelf"), this);
    header->setToolTip(tr("Keywords you expect to need, kept at hand. Drag keywords here "
                          "from the Keyword list. Select some and press Tag (or "
                          "double-click) to add them to the selected images, or drag them "
                          "up onto the tags. Dragging them anywhere else takes them off "
                          "the shelf."));
    l->addWidget(header);

    /*  THE BODY folds away under the band (GradientHeader::setCollapsible): the list,
        its buttons and the grip. */
    QWidget *body = new QWidget(this);
    QVBoxLayout *bl = new QVBoxLayout(body);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(3);
    l->addWidget(body);

    ShelfList *shelfList = new ShelfList(body);
    list = shelfList;
    /*  Ignored horizontally: a long keyword must never widen the dock (it elides). */
    list->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    bl->addWidget(list);

    /*  Tag and Clear, the same shape as the Keyword list's Tag and Filter row: min-width
        0, or the global QPushButton floor would widen the whole dock. */
    QHBoxLayout *btnRow = new QHBoxLayout;
    btnRow->setContentsMargins(0, 0, 0, 0);
    btnRow->setSpacing(4);
    tagBtn = new QPushButton(tr("Tag"), body);
    clearBtn = new QPushButton(tr("Clear"), body);
    for (QPushButton *b : {tagBtn, clearBtn}) {
        b->setStyleSheet("QPushButton { min-width: 0; }");
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setFocusPolicy(Qt::NoFocus);
        btnRow->addWidget(b, 1);
    }
    bl->addLayout(btnRow);

    /*  The grip sets the LIST's fixed height (and restores the saved one): the space it
        gives or takes comes from the Keyword list at the bottom of the dock, never from
        the tags above (see Utilities/resizegrip.h). */
    bl->addWidget(new ResizeGrip(list, kShelfHeightKey, kDefaultHeight, kMinHeight,
                                 kMaxHeight, body));
    header->setCollapsible(body, "KeywordsDock/Expanded/Shelf");

    shelfList->onAdd = [this](const QStringList &p) { addPaths(p); };
    /*  QUEUED: this runs inside the list's own startDrag, and rebuild clears the list
        whose drag is still unwinding. */
    shelfList->onDraggedAway = [this](const QStringList &p) {
        QMetaObject::invokeMethod(this, [this, p] { removePaths(p); },
                                  Qt::QueuedConnection);
    };

    connect(tagBtn, &QPushButton::clicked, this, &KeywordShelf::tagSelected);
    connect(clearBtn, &QPushButton::clicked, this, [this] {
        removePaths(selectedPaths());
    });
    connect(list, &QListWidget::itemDoubleClicked, this, [this] { tagSelected(); });
    connect(list, &QListWidget::itemSelectionChanged, this, &KeywordShelf::updateButtons);

    /*  Follow the Keyword list: a rename or re-file moves the shelved keyword with it;
        any other change can make one unfiled (deleted), which redraws it red. */
    if (vocab) {
        connect(vocab, &KeywordVocab::pathChanged, this, &KeywordShelf::onPathChanged);
        connect(vocab, &QAbstractItemModel::modelReset, this, &KeywordShelf::rebuild);
        connect(vocab, &QAbstractItemModel::rowsInserted, this, &KeywordShelf::rebuild);
        connect(vocab, &QAbstractItemModel::rowsRemoved, this, &KeywordShelf::rebuild);
    }

    if (G::settings) paths = G::settings->value(kShelfKey).toStringList();
    paths.removeAll(QString());
    rebuild();
}

void KeywordShelf::setSelectionSize(int n)
{
    if (n == selectionSize) return;
    selectionSize = n;
    updateButtons();
}

void KeywordShelf::addPaths(const QStringList &add)
{
    bool changed = false;
    for (const QString &p : add) {
        if (p.isEmpty()) continue;
        const QString f = keywordFold(p);
        const bool have = std::any_of(paths.cbegin(), paths.cend(),
            [&f](const QString &q) { return keywordFold(q) == f; });
        if (have) continue;
        paths << p;
        changed = true;
    }
    if (!changed) return;
    rebuild();
    save();
}

void KeywordShelf::removePaths(const QStringList &remove)
{
    if (remove.isEmpty()) return;
    const qsizetype before = paths.size();
    for (const QString &p : remove) paths.removeAll(p);
    if (paths.size() == before) return;
    rebuild();
    save();
}

void KeywordShelf::onPathChanged(const QString &oldPath, const QString &newPath)
{
    if (oldPath.isEmpty() || oldPath == newPath) return;
    const QString prefix = oldPath + "|";
    bool changed = false;
    QStringList moved;
    for (const QString &p : std::as_const(paths)) {
        QString n = p;
        if (p == oldPath) n = newPath;
        else if (p.startsWith(prefix)) n = newPath + p.mid(oldPath.size());
        changed |= n != p;
        /*  A merge can land two shelved keywords on one path: keep one. */
        const QString f = keywordFold(n);
        if (std::none_of(moved.cbegin(), moved.cend(),
                         [&f](const QString &q) { return keywordFold(q) == f; }))
            moved << n;
    }
    if (!changed) return;
    paths = moved;
    rebuild();
    save();
}

void KeywordShelf::save() const
{
    if (G::settings) G::settings->setValue(kShelfKey, paths);
}

QStringList KeywordShelf::selectedPaths() const
{
    QStringList out;
    for (QListWidgetItem *it : list->selectedItems())
        out << it->data(Qt::UserRole).toString();
    return out;
}

void KeywordShelf::rebuild()
{
/*
    ALPHABETICAL BY LEAF, the name the user sees, then by path so two Vancouvers sit
    together in a stable order. A leaf shared by two shelved keywords is shown with its
    whole path, as the tags do, so the two are told apart; a keyword no longer in the
    Keyword list is drawn red, like an unfiled tag, and Tag skips it.
*/
    const QStringList keep = selectedPaths();

    std::sort(paths.begin(), paths.end(), [](const QString &a, const QString &b) {
        const int c = QString::compare(keywordLeafOf(a), keywordLeafOf(b),
                                       Qt::CaseInsensitive);
        if (c != 0) return c < 0;
        return QString::compare(a, b, Qt::CaseInsensitive) < 0;
    });
    QHash<QString, int> leafUses;
    for (const QString &p : std::as_const(paths)) leafUses[keywordFold(keywordLeafOf(p))]++;

    const QSignalBlocker block(list);
    list->clear();
    for (const QString &p : std::as_const(paths)) {
        const QString leaf = keywordLeafOf(p);
        const bool unfiled = vocab && !vocab->indexForPath(p).isValid();
        const bool collides = leafUses.value(keywordFold(leaf)) > 1;
        QListWidgetItem *it = new QListWidgetItem((unfiled || collides) ? p : leaf, list);
        it->setData(Qt::UserRole, p);
        if (unfiled) {
            it->setForeground(G::unfiledKeywordColor);
            it->setToolTip(p + tr("\n\nNo longer in your keyword list, so it cannot be "
                                  "tagged. Clear it, or drag it off the shelf."));
        }
        else it->setToolTip(p);
        if (keep.contains(p)) it->setSelected(true);
    }
    updateButtons();
}

void KeywordShelf::updateButtons()
{
    const int nKeys = list->selectedItems().size();
    const QString kw = nKeys == 1 ? tr("keyword") : tr("keywords");

    tagBtn->setEnabled(nKeys > 0 && selectionSize > 0);
    tagBtn->setToolTip(
        nKeys == 0 ? (paths.isEmpty()
                         ? tr("Drag keywords onto the shelf from the Keyword list first.")
                         : tr("Select keywords on the shelf to tag the selected images "
                              "with them."))
        : selectionSize == 0 ? tr("Select the images to tag first.")
        : tr("Add the selected %1 to the %2 selected image%3.")
              .arg(kw).arg(selectionSize).arg(selectionSize == 1 ? "" : "s"));

    clearBtn->setEnabled(nKeys > 0);
    clearBtn->setToolTip(
        nKeys == 0 ? (paths.isEmpty() ? tr("The shelf is empty.")
                                      : tr("Select keywords on the shelf to take them "
                                           "off it."))
        : tr("Take the selected %1 off the shelf. Your keyword list and images are not "
             "changed.").arg(kw));
}

void KeywordShelf::tagSelected()
{
    const QStringList sel = selectedPaths();
    if (sel.isEmpty()) return;
    if (selectionSize == 0) {
        G::popup->showPopup(tr("No images are selected. Select the images to tag first."),
                            2500);
        return;
    }
    QStringList ok;
    for (const QString &p : sel)
        if (!vocab || vocab->indexForPath(p).isValid()) ok << p;
    if (ok.size() < sel.size()) {
        G::popup->showPopup(ok.isEmpty()
            ? tr("Not tagged: the selected shelf keywords are no longer in your keyword "
                 "list.")
            : tr("%1 shelf keyword(s) no longer in your keyword list were skipped.")
                  .arg(sel.size() - ok.size()), 3500);
    }
    if (!ok.isEmpty()) emit tagRequested(ok);
}
