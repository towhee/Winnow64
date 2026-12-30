#include "findbar.h"
#include "Main/global.h"
#include <functional>

FindBar::FindBar(QTextEdit *target, QWidget *parent) : QWidget(parent), target(target)
{
    const bool stepButtons = target != nullptr;
    const QString findKey = QKeySequence(QKeySequence::Find)
                                .toString(QKeySequence::NativeText);

    edit = new QLineEdit(this);
    edit->setPlaceholderText("Find");
    edit->setClearButtonEnabled(true);
    edit->setToolTip(stepButtons
        ? "Find text on this page (" + findKey + "). Enter goes to the next match, "
          "Shift+Enter to the previous one, Esc clears."
        : "Show only the rows that contain these words (" + findKey + "). Esc clears.");
    edit->installEventFilter(this);
    connect(edit, &QLineEdit::textChanged, this, &FindBar::findChanged);

    statusLabel = new QLabel(this);

    QHBoxLayout *row = new QHBoxLayout(this);
    row->setContentsMargins(9, 6, 9, 6);
    row->addWidget(edit, 1);
    row->addWidget(statusLabel);

    if (stepButtons) {
        const QString nextKey = QKeySequence(QKeySequence::FindNext)
                                    .toString(QKeySequence::NativeText);
        const QString prevKey = QKeySequence(QKeySequence::FindPrevious)
                                    .toString(QKeySequence::NativeText);
        QToolButton *prevBtn = new QToolButton(this);
        prevBtn->setArrowType(Qt::UpArrow);
        prevBtn->setToolTip("Previous match (Shift+Enter, " + prevKey + ")");
        prevBtn->setFocusPolicy(Qt::NoFocus);
        connect(prevBtn, &QToolButton::clicked, this, &FindBar::findPrevious);
        QToolButton *nextBtn = new QToolButton(this);
        nextBtn->setArrowType(Qt::DownArrow);
        nextBtn->setToolTip("Next match (Enter, " + nextKey + ")");
        nextBtn->setFocusPolicy(Qt::NoFocus);
        connect(nextBtn, &QToolButton::clicked, this, &FindBar::findNext);
        row->addWidget(prevBtn);
        row->addWidget(nextBtn);
        connect(this, &FindBar::findChanged, this, &FindBar::find);
        connect(this, &FindBar::findNext, this, [this] { step(+1); });
        connect(this, &FindBar::findPrevious, this, [this] { step(-1); });
    }
}

void FindBar::addAllHelpButton()
{
    if (allBtn) return;
    allBtn = new QToolButton(this);
    allBtn->setText("All help");
    allBtn->setCheckable(true);
    allBtn->setFocusPolicy(Qt::NoFocus);
    allBtn->setToolTip("Look in every help topic, not only this one (" + QKeySequence(
        Qt::CTRL | Qt::SHIFT | Qt::Key_F).toString(QKeySequence::NativeText) + ")");
    connect(allBtn, &QToolButton::toggled, this, &FindBar::allHelpChanged);
    static_cast<QHBoxLayout *>(layout())->insertWidget(1, allBtn);
    refresh();                      // colors the button
}

bool FindBar::isAllHelp() const
{
    return allBtn && allBtn->isChecked();
}

void FindBar::toggleAllHelp()
{
    if (allBtn) allBtn->toggle();
}

void FindBar::setState(const QString &text, bool allHelp)
{
    // this, not edit: the field's own clear button listens to its textChanged
    const QSignalBlocker block(this);
    edit->setText(text);
    if (allBtn) allBtn->setChecked(allHelp);
}

QString FindBar::text() const
{
    return edit->text();
}

void FindBar::setStatus(const QString &status)
{
    statusLabel->setText(status);
}

void FindBar::setFieldToolTip(const QString &tip)
{
    edit->setToolTip(tip);
}

void FindBar::focusFind()
{
    edit->setFocus(Qt::ShortcutFocusReason);
    edit->selectAll();
}

bool FindBar::eventFilter(QObject *obj, QEvent *e)
{
    if (obj == edit && e->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            if (ke->modifiers() & Qt::ShiftModifier) emit findPrevious();
            else emit findNext();
            return true;
        }
        if (ke->key() == Qt::Key_Escape && !edit->text().isEmpty()) {
            edit->clear();
            return true;
        }
    }
    return QWidget::eventFilter(obj, e);
}

int FindBar::filterTree(QTreeWidget *tree, const QString &text)
{
    const QStringList words = text.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    int shown = 0;

    /* context = the text of the row's parents, so a section name counts for its rows */
    std::function<bool(QTreeWidgetItem *, const QString &)> walk =
        [&](QTreeWidgetItem *item, const QString &context) -> bool {
        QString rowText = context;
        for (int c = 0; c < tree->columnCount(); ++c) rowText += ' ' + item->text(c);
        bool self = true;
        for (const QString &w : words)
            if (!rowText.contains(w, Qt::CaseInsensitive)) { self = false; break; }
        bool anyChild = false;
        for (int i = 0; i < item->childCount(); ++i)
            if (walk(item->child(i), rowText)) anyChild = true;
        /* a section shows when it has a matching row; a row when it matches */
        const bool visible = item->childCount() ? anyChild : self;
        item->setHidden(!visible);
        if (visible && item->childCount() == 0) ++shown;
        return visible;
    };
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
        walk(tree->topLevelItem(i), QString());
    tree->expandAll();
    return shown;
}

void FindBar::find(const QString &findText)
{
    matches.clear();
    currentMatch = -1;
    if (!target) return;
    if (isAllHelp()) {              // the owner searches and sets the status
        target->setExtraSelections({});
        return;
    }
    if (findText.isEmpty()) {
        target->setExtraSelections({});
        setStatus(QString());
        return;
    }

    // QTextDocument::find is case-insensitive by default; a hit's cursor carries
    // the hit as its selection, and the next search starts after it.
    QTextDocument *doc = target->document();
    QTextCursor c(doc);
    while (true) {
        c = doc->find(findText, c);
        if (c.isNull()) break;
        matches.append(c);
    }
    if (matches.isEmpty()) {
        target->setExtraSelections({});
        setStatus("No matches");
        return;
    }

    // start at the first match on or below the top of the view, so typing finds the
    // text where the reader is, not back at the top of the document
    const int top = target->cursorForPosition(QPoint(0, 0)).position();
    currentMatch = 0;
    for (int i = 0; i < matches.size(); ++i) {
        if (matches.at(i).selectionStart() >= top) { currentMatch = i; break; }
    }
    showMatches();
}

void FindBar::refresh()
{
    /* here, not in the constructor, so a theme change recolors it: the app's tool
       buttons have no frame, and this one must show whether it is on */
    if (allBtn) {
        allBtn->setStyleSheet(QString(
            "QToolButton { border: 1px solid %1; border-radius: 4px; padding: 2px 8px; }"
            "QToolButton:checked { background: %2; color: %3; }")
            .arg(G::disabledColor.name(), G::findCurrentColor.name(),
                 G::backgroundColor.name()));
    }
    if (target) find(edit->text());
}

void FindBar::step(int direction)
{
    if (!target || matches.isEmpty()) return;
    const int n = static_cast<int>(matches.size());
    currentMatch = ((currentMatch + direction) % n + n) % n;
    showMatches();
}

void FindBar::showMatches()
{
    QList<QTextEdit::ExtraSelection> sels;
    sels.reserve(matches.size());
    QTextCharFormat all;
    all.setBackground(G::findMatchColor);
    for (int i = 0; i < matches.size(); ++i) {
        if (i == currentMatch) continue;
        sels.append({matches.at(i), all});
    }
    // the current match last, so it paints over its neighbors
    QTextCharFormat cur;
    cur.setBackground(G::findCurrentColor);
    cur.setForeground(G::backgroundColor);
    sels.append({matches.at(currentMatch), cur});
    target->setExtraSelections(sels);
    setStatus(QString("%1 of %2").arg(currentMatch + 1).arg(matches.size()));

    // centre the match when it is off screen or hugging an edge
    const QRect r = target->cursorRect(matches.at(currentMatch));
    const int h = target->viewport()->height();
    if (r.top() < h / 8 || r.bottom() > h - h / 8) {
        QScrollBar *vbar = target->verticalScrollBar();
        vbar->setValue(vbar->value() + r.center().y() - h / 2);
    }
}
