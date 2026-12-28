#include "Views/keywordshelf.h"
#include "Views/keywordspanelmenu.h"

#include "Datamodel/keywordvocab.h"
#include "Main/dockwidget.h"
#include "Main/global.h"
#include "Metadata/keywordpaths.h"
#include "Utilities/gradientheader.h"
#include "Utilities/htmlwindow.h"
#include "Utilities/msgbox.h"
#include "Utilities/popup.h"
#include "Utilities/resizegrip.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QScrollBar>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

/*
    See keywordshelf.h. kVocabNodeMime is the Keyword list's drag (Views/keywordtags.cpp
    defines it); the shelf takes it in, and sends out its own.
*/
extern const char *kVocabNodeMime;
extern const char *kKeywordTagsMime;     // Views/keywordtags.cpp
const char *KeywordShelf::mimeType = "application/x-winnow-keyword-shelf";

namespace {

const char *kShelfKey = "KeywordShelf";
const char *kShelfHeightKey = "KeywordShelfHeight";
const char *kShelfGroupKey = "KeywordShelfGroup";
const int kDefaultHeight = 78;
const int kMinHeight = 34;
const int kMaxHeight = 800;

/*
    PARAGRAPH LAYOUT'S ITEMS, painted here rather than by the style:

      [ Heron ] • [ Kingfisher ] • [ Osprey ]

    Each item is its keyword plus padding, then a bullet separator in the item's own
    trailing slot (none after the last keyword). Only the keyword part highlights, in
    G::selectionColor, when selected OR hovered, so the pointer shows which keyword a
    click or drag will take. NEVER TRUNCATED: a keyword wider than the viewport (a long
    path) takes a row of its own and wraps onto as many lines as it needs.
*/
class ParagraphDelegate : public QStyledItemDelegate
{
public:
    explicit ParagraphDelegate(QListView *view) : QStyledItemDelegate(view), view(view) {}

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override
    {
        const QFontMetrics fm(option.font);
        const QString text = index.data(Qt::DisplayRole).toString();
        const int extra = 2 * kPad + bulletWidth(fm, index);
        /*  ROUNDED UP, plus a pixel: on a Retina screen the advance is fractional, and an
            item sized to the truncated int was a hair too narrow -- drawText then wrapped
            the last letter of a short name onto a second line. */
        const int w = int(std::ceil(QFontMetricsF(option.font).horizontalAdvance(text)))
                      + 1 + extra;
        const int maxW = view->viewport()->width() - 2 * view->spacing() - 2;
        if (maxW <= extra + 20 || w <= maxW) return QSize(w, fm.height() + 4);
        /*  Too wide for one line: the viewport's width, as tall as the wrapped text. */
        const QRect wrapped = fm.boundingRect(QRect(0, 0, maxW - extra, 100000),
                                              kWrap, text);
        return QSize(maxW, wrapped.height() + 4);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const QFontMetrics fm(option.font);
        const int bw = bulletWidth(fm, index);
        QRect chip = option.rect.adjusted(0, 0, -bw, 0);

        p->save();
        const bool hot = (option.state & QStyle::State_Selected)
                         || (option.state & QStyle::State_MouseOver);
        if (hot) p->fillRect(chip, G::selectionColor);

        /*  The item's own color (an unfiled keyword is red), else the view's text. */
        const QVariant fg = index.data(Qt::ForegroundRole);
        QColor textColor = fg.canConvert<QBrush>() ? fg.value<QBrush>().color()
                                                   : option.palette.color(QPalette::Text);
        if (!textColor.isValid()) textColor = option.palette.color(QPalette::Text);
        p->setFont(option.font);
        p->setPen(textColor);
        const QRect textRect = chip.adjusted(kPad, 0, -kPad, 0);
        /*  Wrap ONLY an item sizeHint made taller than one line (a keyword wider than
            the viewport); every other item is drawn on one line whatever the rounding. */
        const bool wrapped = option.rect.height() > fm.height() + 4;
        p->drawText(textRect,
                    Qt::AlignCenter | (wrapped ? kWrap : int(Qt::TextSingleLine)),
                    index.data(Qt::DisplayRole).toString());

        if (bw > 0) {
            p->setPen(G::disabledColor);
            p->drawText(QRect(chip.right() + 1, option.rect.top(), bw, option.rect.height()),
                        Qt::AlignCenter, QString(QChar(0x2022)));
        }
        p->restore();
    }

private:
    static constexpr int kPad = 4;
    /*  A path has few spaces, so wrap anywhere rather than at word breaks only. */
    static constexpr int kWrap = Qt::TextWrapAnywhere;

    /*  The separator's slot: a bullet with a space each side; none after the last. */
    static int bulletWidth(const QFontMetrics &fm, const QModelIndex &index)
    {
        if (!index.model() || index.row() >= index.model()->rowCount() - 1) return 0;
        return fm.horizontalAdvance(QString(" ") + QChar(0x2022) + " ");
    }

    QListView *view;
};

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
        setTextElideMode(Qt::ElideNone);
        /*  PARAGRAPH LAYOUT (2026-12-21 trial, may be reverted: delete this block and
            ParagraphDelegate for the old one-per-line list). The keywords run left to
            right and wrap like words in a paragraph, each item its own text's width.
            Still a QListWidget, so extended selection and the drags are unchanged. */
        setViewMode(QListView::ListMode);
        setFlow(QListView::LeftToRight);
        setWrapping(true);
        setResizeMode(QListView::Adjust);   // re-wrap as the dock is resized
        setMovement(QListView::Static);
        setSpacing(1);
        setItemDelegate(new ParagraphDelegate(this));
        /*  DRAG AND DROP AGAIN, AFTER THE LAYOUT CALLS: QListView::setViewMode and
            setMovement(Static) both switch drag and drop OFF (setDragEnabled(false),
            viewport()->setAcceptDrops(false)). With the viewport refusing, a keyword
            dropped on the shelf fell through to the tag zone around it and was put on
            the selected images instead. */
        setDragEnabled(true);
        setAcceptDrops(true);
        viewport()->setAcceptDrops(true);
        setDragDropMode(QAbstractItemView::DragDrop);
        /*  Hover highlighting (ParagraphDelegate): the viewport must report the pointer. */
        setMouseTracking(true);
        viewport()->setAttribute(Qt::WA_Hover);
    }

    /*  Keywords dropped on the shelf from the Keyword list. */
    std::function<void(const QStringList &)> onAdd;
    /*  A shelf drag that landed nowhere that took it: off the shelf. */
    std::function<void(const QStringList &)> onDraggedAway;
    /*  Right-click on a keyword: its menu (Tag, Remove), at globalPos. */
    std::function<void(const QPoint &globalPos)> onItemMenu;
    /*  Return or Enter in the list: tag, as the Tag button (the default) would. */
    std::function<void()> onReturn;

    /*  How tall the list must be to show every keyword with no scroll bar, at its
        current width ("Fit all"). */
    int contentHeight()
    {
        doItemsLayout();
        int bottom = 0;
        const int scrolled = verticalScrollBar()->value();
        for (int i = 0; i < count(); ++i)
            bottom = std::max(bottom, visualItemRect(item(i)).bottom() + 1 + scrolled);
        return bottom + spacing() + 2 * frameWidth();
    }

protected:
    /*  Right-click on a keyword opens its menu (Qt has already selected it, or kept the
        selection it belongs to). On blank space the event is IGNORED, so it travels up
        to KeywordShelf::contextMenuEvent: the Shelf's menu, the same as its [:]. */
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        if (!itemAt(event->pos()) || !onItemMenu) { event->ignore(); return; }
        onItemMenu(event->globalPos());
        event->accept();
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && onReturn) {
            onReturn();
            event->accept();
            return;
        }
        QListWidget::keyPressEvent(event);
    }

    /*  Only a LEFT double-click tags: a quick double right-click must not. */
    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) { event->accept(); return; }
        QListWidget::mouseDoubleClickEvent(event);
    }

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
        /*  A list keyword, or the selected image tags: shelve them. The shelf's own
            drag: put back, nothing to do -- but ACCEPTED, so the drag does not read it
            as "dropped elsewhere". */
        const char *source = mime->hasFormat(kVocabNodeMime) ? kVocabNodeMime
                             : mime->hasFormat(kKeywordTagsMime) ? kKeywordTagsMime
                             : nullptr;
        if (source && onAdd) {
            QStringList paths;
            for (const QByteArray &p : mime->data(source).split('\n'))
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
        return mime->hasFormat(kVocabNodeMime) || mime->hasFormat(kKeywordTagsMime)
               || mime->hasFormat(KeywordShelf::mimeType);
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
                          "the shelf. Press + to start a new group, and refill the "
                          "shelf from the group list at the top. Changes to the shelf "
                          "are saved in the chosen group."));
    l->addWidget(header);

    /*  GROUP BUTTONS at the band's right end, the Develop bands' [+] [-] [:] run (see
        ScopeHeader): start a new group, remove the chosen group, and the menu.
        A BarBtn takes its own click, so pressing one never folds the section. */
    addGroupBtn = new BarBtn();
    addGroupBtn->setIcon(":/images/icon16/new.png", G::iconOpacity);
    addGroupBtn->setIconSize(QSize(16, 16));
    removeGroupBtn = new BarBtn();
    removeGroupBtn->setIcon(":/images/icon16/minus.png", G::iconOpacity);
    removeGroupBtn->setIconSize(QSize(16, 16));
    menuBtn = new BarBtn();
    menuBtn->setIcon(":/images/icon16/ellipsis_vertical.png", G::iconOpacity);
    menuBtn->setIconSize(QSize(16, 16));
    menuBtn->setToolTip(tr("Shelf group actions and help"));
    header->addTrailingWidget(addGroupBtn);
    header->addTrailingSpacing(G::headerBtnGap);
    header->addTrailingWidget(removeGroupBtn);
    header->addTrailingSpacing(G::headerBtnGap);
    header->addTrailingWidget(menuBtn);
    connect(addGroupBtn, &BarBtn::clicked, this, &KeywordShelf::addGroup);
    connect(removeGroupBtn, &BarBtn::clicked, this, &KeywordShelf::removeGroup);
    connect(menuBtn, &BarBtn::clicked, this, [this] {
        showGroupMenu(menuBtn->mapToGlobal(QPoint(0, menuBtn->height())));
    });

    /*  THE BODY folds away under the band (GradientHeader::setCollapsible): the list,
        its buttons and the grip. */
    QWidget *body = new QWidget(this);
    QVBoxLayout *bl = new QVBoxLayout(body);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(3);
    l->addWidget(body);

    /*  THE GROUP LIST, at the top of the shelf. Ignored horizontally like the list, so a
        long group name never widens the dock: the combo fills the dock's width and its
        drop-down is widened to the longest name (updateGroupUi). activated, not
        currentIndexChanged: only the user's own pick refills the shelf. BLANK when no
        group is chosen (no placeholder text): that is how Clear leaves it. */
    groupCombo = new QComboBox(body);
    groupCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    groupCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    groupCombo->setMinimumContentsLength(8);
    groupCombo->setFocusPolicy(Qt::NoFocus);
    bl->addWidget(groupCombo);
    connect(groupCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int i) {
        if (i >= 0 && i < groups.size()) selectGroup(groups.at(i).name);
    });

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
    /*  TAG IS THE SHELF'S DEFAULT, as in the Keyword list: drawn as the default button
        because Return or Enter in the list tags (ShelfList::keyPressEvent). The focus
        stays in the list; setDefault is only the look outside a dialog. */
    tagBtn->setDefault(true);
    bl->addLayout(btnRow);

    /*  The grip sets the LIST's fixed height (and restores the saved one): the space it
        gives or takes comes from the Keyword list at the bottom of the dock, never from
        the tags above (see Utilities/resizegrip.h). */
    ResizeGrip *grip;
    bl->addWidget(grip = new ResizeGrip(list, kShelfHeightKey, kDefaultHeight, kMinHeight,
                                 kMaxHeight, body));
    header->setCollapsible(body, "KeywordsDock/Expanded/Shelf");

    grip->SetFitHeight([shelfList] { return shelfList->contentHeight(); });
    shelfList->onItemMenu = [this](const QPoint &at) { showItemMenu(at); };
    shelfList->onReturn = [this] { tagSelected(); };
    shelfList->onAdd = [this](const QStringList &p) { addPaths(p); };
    /*  QUEUED: this runs inside the list's own startDrag, and rebuild clears the list
        whose drag is still unwinding. */
    shelfList->onDraggedAway = [this](const QStringList &p) {
        QMetaObject::invokeMethod(this, [this, p] { removePaths(p); },
                                  Qt::QueuedConnection);
    };

    connect(tagBtn, &QPushButton::clicked, this, &KeywordShelf::tagSelected);
    connect(clearBtn, &QPushButton::clicked, this, &KeywordShelf::clearShelf);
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

    if (G::settings) {
        paths = G::settings->value(kShelfKey).toStringList();
        currentGroup = G::settings->value(kShelfGroupKey).toString();
    }
    paths.removeAll(QString());
    loadGroups();
    /*  A SHELF THAT DIFFERS FROM ITS GROUP (left by a version that did not save changes to
        the group, or by a failed write) lets go of the group: the next change to the
        shelf would otherwise overwrite keywords the group holds. Both keep theirs. */
    if (!matchesGroup()) {
        currentGroup.clear();
        if (G::settings) G::settings->remove(kShelfGroupKey);
    }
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
    saveToGroup();
}

void KeywordShelf::removePaths(const QStringList &remove)
{
    if (remove.isEmpty()) return;
    const qsizetype before = paths.size();
    for (const QString &p : remove) paths.removeAll(p);
    if (paths.size() == before) return;
    rebuild();
    save();
    saveToGroup();
}

void KeywordShelf::clearShelf()
{
/*
    THE GROUP IS LET GO, and nothing is written to it: every other change to the shelf is
    saved in the chosen group (saveToGroup), and saving this one would empty the group.
    Choosing the group again brings its keywords back.
*/
    currentGroup.clear();
    if (G::settings) G::settings->remove(kShelfGroupKey);
    paths.clear();
    rebuild();
    save();
}

void KeywordShelf::onPathChanged(const QString &oldPath, const QString &newPath)
{
    if (oldPath.isEmpty() || oldPath == newPath) return;
    const QString prefix = oldPath + "|";
    /*  One list followed through the rename; true if anything in it moved. */
    auto follow = [&](QStringList &list) {
        bool changed = false;
        QStringList moved;
        for (const QString &p : std::as_const(list)) {
            QString n = p;
            if (p == oldPath) n = newPath;
            else if (p.startsWith(prefix)) n = newPath + p.mid(oldPath.size());
            changed |= n != p;
            /*  A merge can land two keywords on one path: keep one. */
            const QString f = keywordFold(n);
            if (std::none_of(moved.cbegin(), moved.cend(),
                             [&f](const QString &q) { return keywordFold(q) == f; }))
                moved << n;
        }
        if (changed) list = moved;
        return changed;
    };

    /*  THE GROUPS FOLLOW TOO, chosen or not, so a rename never strands a group's
        keyword. */
    for (ShelfGroups::Group &g : groups) {
        if (follow(g.paths) && !ShelfGroups::Save(g.name, g.paths))
            reportFailure(tr("Group \"%1\" could not follow the keyword rename").arg(g.name));
    }
    if (follow(paths)) {
        rebuild();
        save();
    }
    else updateGroupUi();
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
                                  "tagged. Right-click it and choose Remove, or "
                                  "drag it off the shelf."));
        }
        else it->setToolTip(p);
        if (keep.contains(p)) it->setSelected(true);
    }
    updateButtons();
    updateGroupUi();
}

QAction *KeywordShelf::addSelectAll(QMenu *menu)
{
    const QString blocker =
        paths.isEmpty() ? tr("The shelf is empty.")
        : !list->isVisibleTo(this) ? tr("Open the Shelf first: click its band.")
        : list->selectedItems().size() == list->count()
            ? tr("Every shelf keyword is already selected.")
        : QString();
    QAction *a = menu->addAction(tr("Select all"));
    a->setEnabled(blocker.isEmpty());
    a->setToolTip(blocker.isEmpty() ? tr("Select every keyword on the shelf.") : blocker);
    return a;
}

void KeywordShelf::selectAllKeywords()
{
    list->selectAll();
    list->setFocus();       // so Return tags with them, as after a click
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

/* ------------------------------------------------------------------------------ Groups */

void KeywordShelf::loadGroups()
{
    groups = ShelfGroups::All();
    /*  The remembered group was removed, or the database is unavailable: none chosen. */
    if (groupIndex(currentGroup) < 0) currentGroup.clear();
}

int KeywordShelf::groupIndex(const QString &name) const
{
    if (name.isEmpty()) return -1;
    for (int i = 0; i < groups.size(); ++i)
        if (QString::compare(groups.at(i).name, name, Qt::CaseInsensitive) == 0) return i;
    return -1;
}

bool KeywordShelf::matchesGroup() const
{
    const int i = groupIndex(currentGroup);
    if (i < 0) return true;
    QSet<QString> shelf, group;
    for (const QString &p : std::as_const(paths)) shelf.insert(keywordFold(p));
    for (const QString &p : groups.at(i).paths) group.insert(keywordFold(p));
    return shelf == group;
}

void KeywordShelf::selectGroup(const QString &name)
{
/*
    CHOOSING A GROUP REPLACES THE SHELF: cleared, then filled with the group's keywords.
    The group chosen before already holds its own (saveToGroup).
*/
    const int i = groupIndex(name);
    if (i < 0) return;
    currentGroup = groups.at(i).name;
    if (G::settings) G::settings->setValue(kShelfGroupKey, currentGroup);
    paths = groups.at(i).paths;
    paths.removeAll(QString());
    list->clearSelection();
    rebuild();
    save();
}

QString KeywordShelf::addGroupBlocker() const
{
    QString reason;
    if (!ShelfGroups::Available(&reason))
        return tr("Shelf groups are unavailable: %1").arg(reason);
    return QString();
}

QString KeywordShelf::saveShelfBlocker() const
{
    const QString blocker = addGroupBlocker();
    if (!blocker.isEmpty()) return blocker;
    if (paths.isEmpty()) return tr("Drag keywords onto the shelf first.");
    return QString();
}

QString KeywordShelf::groupBlocker() const
{
    QString reason;
    if (!ShelfGroups::Available(&reason))
        return tr("Shelf groups are unavailable: %1").arg(reason);
    if (groups.isEmpty()) return tr("There are no groups yet. Press + to add one.");
    if (groupIndex(currentGroup) < 0) return tr("Choose a group in the list first.");
    return QString();
}

void KeywordShelf::reportFailure(const QString &what) const
{
    const QString msg = what + ": " + ShelfGroups::LastError();
    G::issue("Warning", msg, "KeywordShelf");
    if (G::popup) G::popup->showPopup(msg, 4000);
}

void KeywordShelf::addGroup()
{
/*
    A NEW GROUP STARTS EMPTY, and so does the shelf: name it, then drag its keywords on,
    each saved in the group as it lands. Nothing changes until the name is given, so
    Cancel leaves the shelf as it was. The group chosen before keeps its keywords. (A
    group made FROM the shelf's keywords is saveShelfAsGroup.)
*/
    const QString blocker = addGroupBlocker();
    if (!blocker.isEmpty()) {
        /*  Only reached from the [+] while it is disabled through a race; the button and
            the menu item grey with the same reason. */
        if (G::popup) G::popup->showPopup(blocker, 3000);
        return;
    }
    bool ok = false;
    const QString name = InputBox::getText(
        this, tr("Add Shelf Group"),
        tr("Name of the new group (the shelf is cleared, ready for its keywords):"),
        QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    /*  Never replace here: an empty group over an existing one would lose its keywords. */
    const int existing = groupIndex(name);
    if (existing >= 0) {
        MsgBox::warning(this, tr("Add Shelf Group"),
                        tr("A group named \"%1\" already exists. Choose another name.")
                            .arg(groups.at(existing).name));
        return;
    }
    if (!ShelfGroups::Save(name, QStringList())) {
        reportFailure(tr("The group \"%1\" could not be saved").arg(name));
        return;
    }
    loadGroups();
    selectGroup(name);      // chosen, and the shelf now holds its (no) keywords
}

void KeywordShelf::saveShelfAsGroup()
{
    const QString blocker = saveShelfBlocker();
    if (!blocker.isEmpty()) {
        if (G::popup) G::popup->showPopup(blocker, 3000);
        return;
    }
    bool ok = false;
    const QString name = InputBox::getText(
        this, tr("Save Shelf as Group"),
        tr("Save the %1 keyword(s) on the shelf as a group named:").arg(paths.size()),
        QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    const int existing = groupIndex(name);
    if (existing >= 0) {
        const auto answer = MsgBox::question(
            this, tr("Save Shelf as Group"),
            tr("A group named \"%1\" already exists.\n\nReplace its keywords with the "
               "keywords on the shelf?").arg(groups.at(existing).name),
            QMessageBox::Yes | QMessageBox::No);
        if (answer != QMessageBox::Yes) return;
    }
    if (!ShelfGroups::Save(name, paths)) {
        reportFailure(tr("The group \"%1\" could not be saved").arg(name));
        return;
    }
    currentGroup = name;
    if (G::settings) G::settings->setValue(kShelfGroupKey, currentGroup);
    loadGroups();
    updateGroupUi();
}

void KeywordShelf::removeGroup()
{
    const QString blocker = groupBlocker();
    if (!blocker.isEmpty()) {
        if (G::popup) G::popup->showPopup(blocker, 3000);
        return;
    }
    const auto answer = MsgBox::question(
        this, tr("Remove Shelf Group"),
        tr("Remove the group \"%1\"?\n\nThe keywords on the shelf stay where they are. "
           "Your keyword list and images are not changed.").arg(currentGroup),
        QMessageBox::Yes | QMessageBox::No);
    if (answer != QMessageBox::Yes) return;
    if (!ShelfGroups::Remove(currentGroup)) {
        reportFailure(tr("The group \"%1\" could not be removed").arg(currentGroup));
        return;
    }
    currentGroup.clear();
    if (G::settings) G::settings->remove(kShelfGroupKey);
    loadGroups();
    updateGroupUi();
}

void KeywordShelf::saveToGroup()
{
/*
    THE GROUP IN MEMORY CHANGES ONLY IF THE WRITE DID, so choosing the group again shows
    what is really stored. A failed write is told to the user; the next change to the
    shelf writes the whole list again.
*/
    const int i = groupIndex(currentGroup);
    if (i < 0) return;
    if (!ShelfGroups::Save(groups.at(i).name, paths)) {
        reportFailure(tr("The change to the shelf could not be saved in the group \"%1\"")
                          .arg(groups.at(i).name));
        return;
    }
    groups[i].paths = paths;
    updateGroupUi();
}

void KeywordShelf::renameGroup()
{
    const QString blocker = groupBlocker();
    if (!blocker.isEmpty()) {
        if (G::popup) G::popup->showPopup(blocker, 3000);
        return;
    }
    bool ok = false;
    const QString name = InputBox::getText(
        this, tr("Rename Shelf Group"), tr("New name for the group \"%1\":").arg(currentGroup),
        QLineEdit::Normal, currentGroup, &ok).trimmed();
    if (!ok || name.isEmpty() || name == currentGroup) return;
    /*  Another group already has the name (a change of case alone is a rename). */
    const int other = groupIndex(name);
    if (other >= 0 && other != groupIndex(currentGroup)) {
        MsgBox::warning(this, tr("Rename Shelf Group"),
                        tr("A group named \"%1\" already exists. Choose another name.")
                            .arg(groups.at(other).name));
        return;
    }
    if (!ShelfGroups::Rename(currentGroup, name)) {
        reportFailure(tr("The group \"%1\" could not be renamed").arg(currentGroup));
        return;
    }
    currentGroup = name;
    if (G::settings) G::settings->setValue(kShelfGroupKey, currentGroup);
    loadGroups();
    updateGroupUi();
}

void KeywordShelf::removeAllGroups()
{
    QString reason;
    if (groups.isEmpty() || !ShelfGroups::Available(&reason)) return;
    const auto answer = MsgBox::question(
        this, tr("Remove All Shelf Groups"),
        tr("Remove all %1 shelf groups?\n\nThe keywords on the shelf stay where they are. "
           "Your keyword list and images are not changed.").arg(groups.size()),
        QMessageBox::Yes | QMessageBox::No);
    if (answer != QMessageBox::Yes) return;
    if (!ShelfGroups::RemoveAll()) {
        reportFailure(tr("The shelf groups could not be removed"));
        return;
    }
    currentGroup.clear();
    if (G::settings) G::settings->remove(kShelfGroupKey);
    loadGroups();
    updateGroupUi();
}

void KeywordShelf::contextMenuEvent(QContextMenuEvent *event)
{
    /*  Blank space in the list, the band, the group combo, the button row: all reach
        here (a keyword's own menu is ShelfList's), and get the same menu as the [:]. */
    showGroupMenu(event->globalPos());
    event->accept();
}

void KeywordShelf::showGroupMenu(const QPoint &globalPos)
{
/*
    EVERY ITEM IS ALWAYS LISTED; one that cannot act now is greyed with its reason as
    its tooltip (setToolTipsVisible), so the menu says what the shelf can do and why not.
*/
    QMenu menu(this);
    menu.setToolTipsVisible(true);
    auto add = [&menu](const QString &text, const QString &blocker, const QString &tip) {
        QAction *a = menu.addAction(text);
        a->setEnabled(blocker.isEmpty());
        a->setToolTip(blocker.isEmpty() ? tip : blocker);
        return a;
    };
    QString dbReason;
    const bool db = ShelfGroups::Available(&dbReason);
    const QString name = currentGroup.isEmpty() ? QString()
                                                : " \"" + currentGroup + "\"";

    QAction *aSelectAll = addSelectAll(&menu);
    menu.addSeparator();
    QAction *aAdd = add(tr("Add group..."), addGroupBlocker(),
                        tr("Name a new group and clear the shelf, ready for the group's "
                           "keywords."));
    QAction *aSaveAs = add(tr("Save shelf as group..."), saveShelfBlocker(),
                           tr("Save the keywords now on the shelf as a new group."));
    QAction *aRemove = add(tr("Remove group%1").arg(name), groupBlocker(),
                           tr("Remove the chosen group. The shelf keeps its keywords."));
    QAction *aRename = add(tr("Rename group%1...").arg(name), groupBlocker(),
                           tr("Give the chosen group a new name."));
    QAction *aRemoveAll = add(
        tr("Remove all groups..."),
        !db ? tr("Shelf groups are unavailable: %1").arg(dbReason)
            : groups.isEmpty() ? tr("There are no groups to remove.") : QString(),
        tr("Remove every shelf group. The shelf keeps its keywords."));
    KeywordsPanelMenu::AddPanelItems(&menu, this);
    menu.addSeparator();
    QAction *aHelp = menu.addAction(tr("Keywords help"));

    QAction *chosen = menu.exec(globalPos);
    if (!chosen) return;
    if (chosen == aSelectAll) selectAllKeywords();
    else if (chosen == aAdd) addGroup();
    else if (chosen == aSaveAs) saveShelfAsGroup();
    else if (chosen == aRemove) removeGroup();
    else if (chosen == aRename) renameGroup();
    else if (chosen == aRemoveAll) removeAllGroups();
    else if (chosen == aHelp) showHelp();
}

void KeywordShelf::showHelp()
{
    KeywordsPanelMenu::ShowHelp(this);
}

void KeywordShelf::updateGroupUi()
{
    if (!groupCombo) return;
    QString dbReason;
    const bool db = ShelfGroups::Available(&dbReason);
    const int cur = groupIndex(currentGroup);

    {
        const QSignalBlocker block(groupCombo);
        groupCombo->clear();
        int widest = 0;
        const QFontMetrics fm(groupCombo->font());
        for (int i = 0; i < groups.size(); ++i) {
            const ShelfGroups::Group &g = groups.at(i);
            groupCombo->addItem(g.name);
            groupCombo->setItemData(i, tr("%1 keyword(s): %2")
                                           .arg(g.paths.size())
                                           .arg(g.paths.join(", ")),
                                    Qt::ToolTipRole);
            widest = std::max(widest, fm.horizontalAdvance(g.name));
        }
        groupCombo->setCurrentIndex(cur);
        /*  The drop-down shows every name whole, however narrow the dock. */
        groupCombo->view()->setMinimumWidth(widest + 40);
    }

    groupCombo->setEnabled(db && !groups.isEmpty());
    groupCombo->setToolTip(
        !db ? tr("Shelf groups are unavailable: %1").arg(dbReason)
        : groups.isEmpty()
            ? tr("No shelf groups yet. Press + to add one.")
        : cur < 0 ? tr("Choose a group to clear the shelf and fill it with the group's "
                       "keywords.")
        : tr("The shelf holds the keywords of \"%1\", and changes to the shelf are saved "
             "in it. Choose another group to fill the shelf with that group's keywords.")
              .arg(currentGroup));

    const QString addBlock = addGroupBlocker();
    addGroupBtn->setEnabled(addBlock.isEmpty());
    addGroupBtn->setToolTip(addBlock.isEmpty()
                                ? tr("Add group: name a new group and clear the shelf, "
                                     "ready for the group's keywords")
                                : addBlock);
    const QString removeBlock = groupBlocker();
    removeGroupBtn->setEnabled(removeBlock.isEmpty());
    removeGroupBtn->setToolTip(removeBlock.isEmpty()
                                   ? tr("Remove the group \"%1\". The shelf keeps its "
                                        "keywords.").arg(currentGroup)
                                   : removeBlock);

    /*  CLEAR acts on the keywords AND the chosen group, so it is gated here, which every
        change to either ends in. An empty group still chosen can be let go. */
    clearBtn->setEnabled(!paths.isEmpty() || cur >= 0);
    clearBtn->setToolTip(
        paths.isEmpty() && cur < 0 ? tr("The shelf is empty.")
        : cur < 0 ? tr("Take every keyword off the shelf. Your keyword list and images are "
                       "not changed.")
        : tr("Take every keyword off the shelf and choose no group. The group \"%1\" "
             "keeps its keywords. Your keyword list and images are not changed.")
              .arg(currentGroup));
}

void KeywordShelf::showItemMenu(const QPoint &globalPos)
{
/*
    A shelf keyword's menu, acting on the SELECTED keywords (a right-click on one outside
    the selection selects it first). Tag greys with its reason; Remove takes just them off
    the shelf (Clear empties it).
*/
    const QStringList sel = selectedPaths();
    if (sel.isEmpty()) return;
    const QString kw = sel.size() == 1 ? tr("keyword") : tr("%1 keywords").arg(sel.size());
    QMenu menu(this);
    menu.setToolTipsVisible(true);
    QAction *aTag = menu.addAction(tr("Tag"));
    aTag->setEnabled(selectionSize > 0);
    aTag->setToolTip(selectionSize > 0
                         ? tr("Add the selected %1 to the %2 selected image(s).")
                               .arg(kw).arg(selectionSize)
                         : tr("Select the images to tag first."));
    QAction *aRemove = menu.addAction(tr("Remove"));
    aRemove->setToolTip(
        currentGroup.isEmpty()
            ? tr("Take the selected %1 off the shelf. Your keyword list and images are "
                 "not changed.").arg(kw)
            : tr("Take the selected %1 off the shelf and out of the group \"%2\". Your "
                 "keyword list and images are not changed.").arg(kw, currentGroup));
    menu.addSeparator();
    QAction *aSelectAll = addSelectAll(&menu);
    QAction *chosen = menu.exec(globalPos);
    if (chosen == aTag) tagSelected();
    else if (chosen == aSelectAll) selectAllKeywords();
    /*  Queued: the list is still inside its context-menu event. */
    else if (chosen == aRemove)
        QMetaObject::invokeMethod(this, [this, sel] { removePaths(sel); },
                                  Qt::QueuedConnection);
}
